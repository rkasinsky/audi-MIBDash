/*
 * Audi A6 Allroad C7.5 CREC -> MIBDash telemetry bridge
 * Target: Nologo ESP32-C3 Super Mini (4MB Flash, USB-C CDC, Wi-Fi 2.4 GHz + BLE 5.0)
 *
 * Data path:
 *   Vgate vLinker MC+ (BLE GATT 0x18F0) -> ESP32-C3 -> Audi MMI Wi-Fi UDP (CMD1 / TRIP1)
 *
 * Runtime behavior:
 *   - Setup portal WPA2-protected (per-board password requested over USB), never echoes
 *     saved Wi-Fi password into HTML, auto-exits after 5 min if SSID is configured.
 *   - BOOT button (GPIO 9) triggers setup portal ONLY when held 3 s AFTER boot (never
 *     conflicting with ESP32-C3 ROM download mode at power-on).
 *   - Strict AT reply validation (isAtzReply / isAtOkReply); failed header switches abort
 *     that ECU poll and force OBD header restore.
 *   - Page-specific grouped UDS requests with single-query fallback, slower
 *     secondary ECUs (TCU / AWD / AIR) and BLE reconnect after repeated timeouts.
 *   - Negotiates BLE MTU (128 B) and chunks writes to (mtu - 3) so 27-byte multi-DID
 *     knock request works even on 23-byte default MTU; spinlock-guards shared BLE state.
 *   - Resets UDP port to 49162 on Wi-Fi reconnect, mirrors to fixed {49162, 49161, 49160},
 *     and validates "PORT <n>" replies by source IP (MMI gateway) and allowed port range.
 *   - Up to seven minutes of volatile telemetry for MIBDash Save logs.
 */

#include <Arduino.h>
#include <algorithm>
#include <BLEAdvertisedDevice.h>
#include <BLEClient.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEUtils.h>
#if defined(CONFIG_NIMBLE_ENABLED)
#include <esp_timer.h>
#include <host/ble_gap.h>
#endif
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef DEFAULT_MMI_WIFI_SSID
#define DEFAULT_MMI_WIFI_SSID ""
#endif
#ifndef DEFAULT_MMI_WIFI_PASS
#define DEFAULT_MMI_WIFI_PASS ""
#endif
#ifndef DEFAULT_BLE_ADDR
#define DEFAULT_BLE_ADDR ""
#endif
#ifndef DEFAULT_MMI_UDP_HOST
#define DEFAULT_MMI_UDP_HOST "10.173.189.1"
#endif
#ifndef DEFAULT_MMI_UDP_PORT
#define DEFAULT_MMI_UDP_PORT 49162
#endif

#include "crec_protocol.h"
#include "crec_fast.h"
#include "crec_log_server.h"
#include "portal_password.h"
#include "portal_status.h"
#include "portal_page.h"

static constexpr const char* FW_VERSION = "1.3.30-cdud1-esp32c3";

// ESP32-C3 Super Mini pins
static constexpr int PIN_LED = 8;   // On-board blue LED (active LOW)
static constexpr int PIN_BOOT = 9;  // BOOT button (active LOW, polled only after boot)

// Vgate vLinker MC+ BLE GATT UUIDs
static constexpr const char* VLINK_SVC_UUID = "000018f0-0000-1000-8000-00805f9b34fb";
static constexpr const char* VLINK_NOTIFY_UUID = "00002af0-0000-1000-8000-00805f9b34fb";
static constexpr const char* VLINK_WRITE_UUID = "00002af1-0000-1000-8000-00805f9b34fb";

static constexpr uint16_t MMI_LOCAL_CTRL_PORT = 19841;  // Obd.ESP_PORT
static constexpr uint32_t BARO_MAX_AGE_MS = 300000U;
static constexpr uint32_t ELM_TIMEOUT_MS = 1200U;
static constexpr uint32_t ELM_INIT_TIMEOUT_MS = 2800U;
static constexpr uint32_t TICK_BUDGET_MS = 2400U;    // Hard wall-clock cap per tick (<4.5s MMI limit)
static constexpr uint32_t RESTORE_RESERVE_MS = 450U; // Reserved for restoreObdHeader before deadline
static constexpr uint32_t PORTAL_TIMEOUT_MS = 300000U;  // 5 minutes
static constexpr uint8_t MAX_TRANSPORT_ERRORS = 6;

static char gDeviceId[24] = "esp32c3";

// Runtime config (loaded from NVS with secrets.h fallback)
struct RuntimeConfig {
  String wifiSsid;
  String wifiPass;
  String bleAddr;
  String udpHost;
  uint16_t udpPort = DEFAULT_MMI_UDP_PORT;
};

static Preferences gPrefs;
static RuntimeConfig gCfg;
static WiFiUDP gUdp;
static crec::MibBridge gBridge;

// Target UDP port (steerable by MMI "PORT <nnnnn>" reply on UDP 19841)
static uint16_t gActiveUdpPort = DEFAULT_MMI_UDP_PORT;
static bool gMmiPortConfirmed = false;
static uint32_t gLastMmiReplyMs = 0;
static uint32_t gLastSpareCopyMs = 0;
static uint32_t gLastWifiAttemptMs = 0;
static bool gWifiWasConnected = false;

// Setup AP portal state
static bool gPortalMode = false;
static uint32_t gPortalStartedMs = 0;
static WebServer gWebServer(80);
static uint32_t gBootBtnPressedMs = 0;
static char gPortalPass[22] = {};  // Only printed to USB, never served over HTTP.
static crec::PortalStatus gPortalStatus;
static uint32_t gLastPortalView = 0;
static void portalBleTask(void*);

// BLE state (all shared flags guarded by gBleMux)
static portMUX_TYPE gBleMux = portMUX_INITIALIZER_UNLOCKED;
static BLEClient* gBleClient = nullptr;
static BLERemoteCharacteristic* gWriteChar = nullptr;
static BLERemoteCharacteristic* gNotifyChar = nullptr;
static bool gBleReady = false;
static bool gNeedDisconnectNotify = false;
static bool gNeedObdReset = false;
static uint32_t gBleGen = 1;
static uint16_t gBleWriteChunk = 20;
static uint8_t gTransportErrors = 0;
static String gCachedBleAddr;
static uint8_t gCachedBleAddrType = BLE_ADDR_PUBLIC;

static char gRxBuf[512];
static size_t gRxLen = 0;
static bool gRxDone = false;
static bool gRxOverflow = false;
static SemaphoreHandle_t gRxSem = nullptr;

// Per-command polling & retry backoff timestamps
enum PollSlot : uint8_t {
  POLL_BARO = 0,
  POLL_RPM,
  POLL_SPD,
  POLL_COOL,
  POLL_VOLT,
  POLL_RAIL,
  POLL_BOOST,
  POLL_IAT,
  POLL_FUEL,
  POLL_OIL,
  POLL_KNOCK,
  POLL_LAMBDA,
  POLL_SPORT_EXTRA,
  POLL_TCU,
  POLL_TCU_TEMP,
  POLL_DIFF,
  POLL_AIR,
  POLL_AUX,
  POLL_SLOT_COUNT
};

static uint32_t gNextPollMs[POLL_SLOT_COUNT] = {0};
static uint8_t gSlowRoundRobin = 0;
static crec::HeaderRestore gHeaderRestore;
static crec::PromptDrain gDrain;
static bool gHeaderRetry=false;
static crec::BleRetry gBleRetry;
// Selected once at boot. Configuration changes take effect after restart.
static const crec::VehicleProfile* gVehicle=&crec::VEHICLES[0];
static crec::IndividualPoll gIndividual;
static uint32_t gLatePrompts=0, gMissingPrompts=0;
static bool gSlowPending = false;
static crec::PageLease gPageLease;
static crec::SportPoll gSport;
static uint8_t gPage = crec::PAGE_COUNT;
static crec::PollClock gMotionClock, gTemperatureClock;
static uint32_t gAuxWaitingSince=0;
static bool gLastWasMotion=false, gFallback=false;
static crec::OptionalGroup gHighwayGroup;
static crec::OptionalGroup gClutchGroup;
// Each motion layout negotiates its own tail. A six-DID temperature
// request can still collect the pair if longer requests are unsupported.
static crec::InputGroup gInputMotion[3];
static crec::OptionalGroup gInputTemp;
static bool gUseTempInputs=false;
static crec::DriverInputs gInputs{};
static uint32_t gInputsAt=0, gInputsGen=0;
static bool gInputsValid=false;
static crec::BellowsMonitor gBellowsMonitor;
static crec::OptionalGroup gAirGroup;
static crec::RideFilter gRideFilter;
static bool gTraceAir=false, gAirFlagsSupported=true;
static bool gDiffGroup=true;
#ifndef CREC_DISABLE_HISTORY
static bool gDriveGroup=true;
#endif
static uint32_t gBellowsLast=0;
static bool gBellowsValid=false;
static uint8_t gBellows[4]={};
static uint32_t gFallbackAt=0;
static uint8_t gMotionErrors=0, gTempErrors=0;
static bool gHasBaro = false;
static float gBaroKpa = 100.0f;
static uint32_t gBaroSeenMs = 0;
static uint32_t gLastTripSendMs = 0;
static uint32_t gLastEngineReplyMs = 0;
static bool gTraceEnabled = false;
static uint32_t gTraceStartMs = 0;

#ifndef CREC_DISABLE_HISTORY
// Only loop() reads the live bridge. The worker exclusively owns the history
// and sockets, even while the adapter is scanning or waiting for a reply.
struct HistoryUpdate {
  crec::LogSample sample;
  crec::LogAccess access;
};
static QueueHandle_t gLogQueue = nullptr;
static crec::LogClock gLogClock;
static crec::DriveObservation gDriveLog;

static void historyTask(void*) {
  static crec::History history;
  static crec::LogServer server;
  crec::LogAccess access{};
  for (;;) {
    HistoryUpdate update;
    if (xQueueReceive(gLogQueue, &update, pdMS_TO_TICKS(20)) == pdTRUE) {
      history.append(update.sample);
      access = update.access;
    }
    if (access.local && WiFi.status() != WL_CONNECTED) access = {};
    server.poll(history, access, millis());
  }
}

#endif

// Opt-in USB diagnostics only. Never write raw BLE responses or Wi-Fi credentials.
static bool traceActive() {
  return gTraceEnabled && millis() - gTraceStartMs < 120000U && Serial;
}

static inline void setLed(bool on) {
  digitalWrite(PIN_LED, on ? LOW : HIGH);
}

static void getBleState(bool& ready, uint32_t& gen) {
  portENTER_CRITICAL(&gBleMux);
  ready = gBleReady;
  gen = gBleGen;
  portEXIT_CRITICAL(&gBleMux);
}

#ifndef CREC_DISABLE_HISTORY
static void recordHistory(uint32_t now) {
  if (!gLogQueue || !gLogClock.due(now)) return;
  bool ble = false;
  uint32_t gen = 0;
  getBleState(ble, gen);
  const bool wifi = gWifiWasConnected && WiFi.status() == WL_CONNECTED;
  const bool confirmed = wifi && gMmiPortConfirmed &&
      now - gLastMmiReplyMs < crec::MMI_REPLY_TTL_MS;
  HistoryUpdate update{};
  update.sample = crec::logSample(gBridge, now, gPageLease.active(now), ble, wifi, confirmed);
  update.sample.drive = gDriveLog.take(now,gen,ble);
  if (ble && gInputsValid && gInputsGen==gen && now-gInputsAt<=crec::DriverInputs::TTL_MS) {
    update.sample.inputs=gInputs;
    update.sample.inputAgePlusOne=uint16_t(now-gInputsAt+1U);
  }
  IPAddress peer;
  if (confirmed && peer.fromString(gCfg.udpHost)) {
    update.access = crec::LogAccess::station(uint32_t(WiFi.localIP()), uint32_t(peer),
                                            uint32_t(WiFi.gatewayIP()), gLastMmiReplyMs);
  }
  // Never wait behind a stalled TCP reader.
  xQueueOverwrite(gLogQueue, &update);
}
#endif

static bool isBleGenLive(uint32_t expectedGen) {
  portENTER_CRITICAL(&gBleMux);
  bool ok = gBleReady && (gBleGen == expectedGen);
  portEXIT_CRITICAL(&gBleMux);
  return ok;
}

static bool takeDisconnectNotify() {
  portENTER_CRITICAL(&gBleMux);
  bool v = gNeedDisconnectNotify;
  gNeedDisconnectNotify = false;
  portEXIT_CRITICAL(&gBleMux);
  return v;
}

static void updateStatusLed(uint32_t nowMs) {
  if (gPortalMode) {
    uint32_t m = nowMs % 1200U;
    setLed((m < 100U) || (m >= 220U && m < 320U));
    return;
  }
  bool bleReady = false;
  uint32_t unusedGen = 0;
  getBleState(bleReady, unusedGen);
  if (WiFi.status() == WL_CONNECTED && bleReady) {
    setLed((nowMs % 2000U) < 60U);
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    setLed((nowMs % 600U) < 150U);
    return;
  }
  setLed((nowMs % 300U) < 150U);
}

static void resetPollTimers() {
  for (int i = 0; i < POLL_SLOT_COUNT; ++i) {
    gNextPollMs[i] = 0;
  }
  gSlowRoundRobin = 0;
  gHeaderRestore = {};
  gIndividual = {};
  gDrain={};
  gHeaderRetry=false;
  gAuxWaitingSince = 0;
  gSport = {};
  gSlowPending = false;
  gPageLease.page=crec::BACKGROUND;
  gPage=crec::PAGE_COUNT;
  gHighwayGroup={};
  gClutchGroup={};
  for (auto& group : gInputMotion) group={};
  gInputTemp={};
  gUseTempInputs=gInputsValid=false;
  gBellowsMonitor={};
  gAirGroup={};
  gRideFilter={};
  gAirFlagsSupported=true;
  gDiffGroup=true;
#ifndef CREC_DISABLE_HISTORY
  gDriveGroup=true;
  gDriveLog.clear();
#endif
  gBellowsLast=0;
  gBellowsValid=false;
  gLastWasMotion=gFallback=false;
  gMotionErrors=gTempErrors=0;
  gHasBaro = false;
  gBaroSeenMs = 0;
  gTransportErrors = 0;
  gLastEngineReplyMs = millis();
}

static bool pollDue(PollSlot slot, uint32_t nowMs) {
  return gNextPollMs[slot] == 0 || static_cast<int32_t>(nowMs - gNextPollMs[slot]) >= 0;
}

static void schedulePoll(PollSlot slot, uint32_t nowMs, uint32_t delayMs) {
  gNextPollMs[slot] = nowMs + delayMs;
}

// ---- NVS Config & Persistent Counters ----

static void loadConfigAndCounters(int64_t& outWireSid, int32_t& outTripId) {
  gPrefs.begin("audicrec", false);
  gVehicle=&crec::loadVehicle(gPrefs);
  gCfg.wifiSsid = gPrefs.getString("ssid", DEFAULT_MMI_WIFI_SSID);
  gCfg.wifiPass = gPrefs.getString("pass", DEFAULT_MMI_WIFI_PASS);
  gCfg.bleAddr = gPrefs.getString("ble", DEFAULT_BLE_ADDR);
  gCfg.udpHost = gPrefs.getString("host", DEFAULT_MMI_UDP_HOST);
  gCfg.udpPort = gPrefs.getUShort("port", DEFAULT_MMI_UDP_PORT);
  if (gCfg.udpHost.isEmpty()) gCfg.udpHost = DEFAULT_MMI_UDP_HOST;
  if (gCfg.udpPort < 1024) gCfg.udpPort = DEFAULT_MMI_UDP_PORT;

  uint32_t bootCount = gPrefs.getUInt("boots", 0) + 1;
  gPrefs.putUInt("boots", bootCount);

  int32_t lastTrip = gPrefs.getInt("trip_id", crec::TRIP_ID_BASE);
  if (lastTrip < crec::TRIP_ID_BASE || lastTrip >= 2147483000) {
    lastTrip = crec::TRIP_ID_BASE;
  }
  int32_t nextTrip = lastTrip + 1;
  gPrefs.putInt("trip_id", nextTrip);
  // A fresh NVS has no ordering relationship to the previous counter.
  // Persist an installation ID instead of broadcasting part of the MAC.
  uint32_t source = gPrefs.getUInt("source", 0);
  if (!source) {
    source = esp_random();
    if (!source) source = 1;
    gPrefs.putUInt("source", source);
  }
  std::snprintf(gDeviceId, sizeof(gDeviceId), "esp32c3-%08lX", (unsigned long)source);
  gPrefs.end();

  outWireSid = crec::WIRE_SID_BASE + static_cast<int64_t>(bootCount) * 1000LL;
  outTripId = nextTrip;
  gActiveUdpPort = gCfg.udpPort;
}

static bool saveWifiConfig(const String& ssid, const String& pass, const String& bleAddr,
                           const crec::VehicleProfile* vehicle) {
  if (!gPrefs.begin("audicrec", false)) return false;
  gPrefs.putString("ssid", ssid);
  gPrefs.putString("pass", pass);
  gPrefs.putString("ble", bleAddr);
  bool saved=gPrefs.getString("ssid") == ssid && gPrefs.getString("pass") == pass &&
             gPrefs.getString("ble") == bleAddr;
  if (saved && vehicle) saved=crec::saveVehicle(gPrefs,*vehicle);
  gPrefs.end();
  return saved;
}

// ---- Setup Portal (WPA2-protected AP "AudiCREC-Setup", never leaks saved password) ----

static String htmlEscape(const String& s) {
  String out;
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); ++i) {
    char c = s[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

static void portalPhase(const char* label) {
  if (!gPortalMode) return;
  portENTER_CRITICAL(&gBleMux);
  gPortalStatus.transition(label);
  portEXIT_CRITICAL(&gBleMux);
}

static void printPortalAccess() {
  Serial.printf("[PORTAL] AP started: SSID=AudiCREC-Setup PASS=%s URL=http://192.168.4.1 (timeout 5m)\n",
                gPortalPass);
}

static void startConfigPortal(bool rotate) {
  if (gPortalMode) return;
  if (!gPrefs.begin("audicrec", false)) {
    Serial.println("[PORTAL] Storage failed");
    return;
  }
  bool loaded = crec::loadPortalPassword(gPrefs, esp_fill_random, rotate, gPortalPass);
  gPrefs.end();
  if (!loaded) {
    Serial.println("[PORTAL] Storage failed");
    return;
  }
  // Keep BLE initialized. Only the AP serves HTTP, never the car's network.
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP("AudiCREC-Setup", gPortalPass)) {
    Serial.println("[PORTAL] AP failed");
    gPortalPass[0] = '\0';
    WiFi.mode(WIFI_STA);
    return;
  }
  gPortalMode = true;
  gPortalStartedMs = millis();
  WiFi.setTxPower(WIFI_POWER_8_5dBm);

  gWebServer.on("/", HTTP_GET, []() {
    const char* passHint = gCfg.wifiPass.isEmpty() ? "Введите пароль" : "Пустое поле сохранит пароль этой сети";
    String html;
    html.reserve(sizeof(PORTAL_START) + sizeof(PORTAL_END) + 2048);
    html += PORTAL_START;
    html += FW_VERSION;
    html += PORTAL_FORM;
    for (const auto& vehicle : crec::VEHICLES) {
      html += "<option value=\"";
      html += vehicle.id;
      html += (&vehicle==gVehicle ? "\" selected>" : "\">");
      html += htmlEscape(vehicle.label);
      html += "</option>";
    }
    html += PORTAL_WIFI;
    html += htmlEscape(gCfg.wifiSsid);
    html += "\"><label for=\"pass\">Пароль Wi-Fi</label>"
            "<input id=\"pass\" name=\"pass\" type=\"password\" autocomplete=\"new-password\" value=\"\" placeholder=\"";
    html += passHint;
    html += "\"><label for=\"ble\">MAC-адрес vLinker</label>"
            "<input id=\"ble\" name=\"ble\" placeholder=\"Автопоиск\" autocapitalize=\"none\" value=\"";
    html += htmlEscape(gCfg.bleAddr);
    html += PORTAL_END;
    gWebServer.sendHeader("Cache-Control", "no-store");
    gWebServer.send(200, "text/html; charset=utf-8", html);
  });

  gWebServer.on("/status", HTTP_GET, []() {
    const uint32_t now = millis();
    portENTER_CRITICAL(&gBleMux);
    gLastPortalView = now;
    const crec::PortalStatus snapshot = gPortalStatus;
    const bool ready = gBleReady;
    const uint32_t gen = gBleGen;
    portEXIT_CRITICAL(&gBleMux);
    char body[96];
    snapshot.json(body, sizeof(body), ready, gen, millis());
    gWebServer.sendHeader("Cache-Control", "no-store");
    gWebServer.send(200, "application/json", body);
  });

  gWebServer.on("/restart", HTTP_POST, []() {
    gWebServer.send(200, "text/plain; charset=utf-8", "ESP перезапускается. Можно закрыть страницу.");
    delay(500);
    ESP.restart();
  });

  gWebServer.on("/save", HTTP_POST, []() {
    String ssid = gWebServer.arg("ssid");
    String pass = gWebServer.arg("pass");
    String ble = gWebServer.arg("ble");
    ssid.trim();
    ble.trim();
    if (ssid.isEmpty()) {
      gWebServer.send(400, "text/plain; charset=utf-8", "Введите название сети Wi-Fi.");
      return;
    }
    // Preserve stored password when form field is left blank for the same SSID
    if (pass.isEmpty() && ssid == gCfg.wifiSsid) {
      pass = gCfg.wifiPass;
    }
    const String id=gWebServer.hasArg("vehicle") ? gWebServer.arg("vehicle") : gVehicle->id;
    const auto* vehicle=crec::vehicleById(id.c_str());
    if (!vehicle || id.length()!=std::strlen(vehicle->id)) {
      gWebServer.send(400, "text/plain; charset=utf-8", "Неизвестный профиль автомобиля.");
      return;
    }
    if (!saveWifiConfig(ssid, pass, ble, vehicle)) {
      gWebServer.send(500, "text/plain; charset=utf-8", "Ошибка сохранения настроек. Проверьте поля и повторите.");
      return;
    }
    gWebServer.send(200, "text/plain; charset=utf-8", "Настройки сохранены. ESP перезапускается.");
    Serial.printf("[PORTAL] Saved SSID='%s' BLE='%s' (password redacted) -> rebooting\n",
                  ssid.c_str(), ble.c_str());
    delay(600);
    ESP.restart();
  });

  gWebServer.begin();
  Serial.println("[PORTAL] AudiCREC-Setup active");
  // The normal loop now exclusively serves HTTP and the USB console.
  if (!gRxSem || xTaskCreate(portalBleTask, "portal-ble", 8192, nullptr, 1, nullptr) != pdPASS) {
    portalPhase("error");
    Serial.println("[PORTAL] BLE worker unavailable");
  }
}

// ---- USB-C Serial Configuration CLI & Post-Boot Button Check ----

static void serviceBootButton(uint32_t nowMs) {
  // Never inspect GPIO 9 during the first 1 s after boot
  if (gPortalMode || nowMs < 1000U) return;
  if (digitalRead(PIN_BOOT) == LOW) {
    if (gBootBtnPressedMs == 0) {
      gBootBtnPressedMs = nowMs;
    } else if ((nowMs - gBootBtnPressedMs) >= 3000U) {
      Serial.println("[BTN] BOOT held 3s -> entering setup portal");
      startConfigPortal(false);
    }
  } else {
    gBootBtnPressedMs = 0;
  }
}

static void printBellows() {
  const uint32_t age=millis()-gBellowsLast;
  if (gBellowsValid && age<60000U)
    Serial.printf("[AIR] dbar FL=%u FR=%u RL=%u RR=%u ageMs=%lu\n",
                  unsigned(gBellows[0]),unsigned(gBellows[1]),unsigned(gBellows[2]),
                  unsigned(gBellows[3]),(unsigned long)age);
}

static void printBridgeStatus() {
  printBellows();
  if (gPortalMode) {
    Serial.printf("[STATUS] fw=%s portal=1 profile=%s\n", FW_VERSION, gVehicle->id);
    return;
  }
  bool bleReady = false;
  uint32_t bleGen = 0;
  getBleState(bleReady, bleGen);
  unsigned history = 0;
#ifndef CREC_DISABLE_HISTORY
  history = unsigned(gLogQueue != nullptr);
#endif
  Serial.printf("[STATUS] fw=%s wifi=%d ip=%s target=%s:%u(conf=%d) ble=%d(gen=%lu,chunk=%u) sid=%lld trip=%ld seq=%ld history=%u heapMin=%lu heapNow=%lu late=%lu missing=%lu profile=%s\n",
                FW_VERSION, static_cast<int>(WiFi.status()),
                WiFi.localIP().toString().c_str(), gCfg.udpHost.c_str(),
                static_cast<unsigned>(gActiveUdpPort), gMmiPortConfirmed ? 1 : 0,
                bleReady ? 1 : 0, static_cast<unsigned long>(bleGen),
                static_cast<unsigned>(gBleWriteChunk),
                static_cast<long long>(gBridge.wireSid()),
                static_cast<long>(gBridge.tripId()), static_cast<long>(gBridge.seq()),
                history, static_cast<unsigned long>(ESP.getMinFreeHeap()),
                (unsigned long)ESP.getFreeHeap(),(unsigned long)gLatePrompts,(unsigned long)gMissingPrompts,gVehicle->id);
}

static void serviceSerialCli() {
  static String line;
  while (Serial.available()) {
    char c = static_cast<char>(Serial.read());
    if (c == '\r') continue;
    if (c != '\n') {
      if (line.length() < 160) line += c;
      continue;
    }
    line.trim();
    if (line.startsWith("WIFI ")) {
      int sp = line.indexOf(' ', 5);
      String ssid = (sp > 5) ? line.substring(5, sp) : line.substring(5);
      String pass = (sp > 5) ? line.substring(sp + 1) : "";
      ssid.trim();
      if (!saveWifiConfig(ssid, pass, gCfg.bleAddr, nullptr)) {
        Serial.println("[CLI] Failed to save configuration");
        line="";
        continue;
      }
      Serial.printf("[CLI] Saved Wi-Fi SSID='%s' (password redacted). Rebooting...\n",
                    ssid.c_str());
      delay(300);
      ESP.restart();
    } else if (line.startsWith("BLE ")) {
      String mac = line.substring(4);
      mac.trim();
      if (mac.equalsIgnoreCase("AUTO")) mac = "";
      if (!saveWifiConfig(gCfg.wifiSsid, gCfg.wifiPass, mac, nullptr)) {
        Serial.println("[CLI] Failed to save configuration");
        line="";
        continue;
      }
      Serial.printf("[CLI] Saved BLE='%s'. Rebooting...\n", mac.c_str());
      delay(300);
      ESP.restart();
    } else if (line.equalsIgnoreCase("PORTAL") || line.equalsIgnoreCase("PORTAL ROTATE")) {
      const bool rotate = line.equalsIgnoreCase("PORTAL ROTATE");
      if (rotate && gPortalMode) {
        Serial.println("[PORTAL] Exit portal before rotation");
      } else {
        startConfigPortal(rotate);
        if (gPortalMode) printPortalAccess();
      }
    } else if (line.equalsIgnoreCase("TRACE") || line.equalsIgnoreCase("TRACE AIR") ||
               line.equalsIgnoreCase("TRACE OFF")) {
      gTraceAir = line.equalsIgnoreCase("TRACE AIR");
      gTraceEnabled = gTraceAir || line.equalsIgnoreCase("TRACE");
      gTraceStartMs = millis();
      Serial.println(gTraceEnabled ? "[TRACE] CMD1, trip coverage and request timings enabled for 120s" : "[TRACE] off");
      if (gTraceAir) Serial.println("[TRACE] raw suspension flags requested");
    } else if (line.length()==11 && line.startsWith("PAGE TEST ") && !gPortalMode &&
               line[10]>='0' && line[10]<'0'+crec::PAGE_COUNT) {
      gPageLease.page=static_cast<crec::Page>(line[10]-'0');
      gPageLease.lastMs=millis();
    } else if (line.equalsIgnoreCase("STATUS")) {
      printBridgeStatus();
    } else if (!line.isEmpty()) {
      Serial.println("[CLI] Commands: STATUS | TRACE | TRACE AIR | TRACE OFF | WIFI <ssid> <pass> | BLE <mac|AUTO> | PORTAL | PORTAL ROTATE");
    }
    line = "";
  }
}

// ---- Wi-Fi & UDP Transport to Audi MMI ----

static void sendUdpRaw(const char* payload, size_t len, uint16_t port) {
  if (len == 0 || WiFi.status() != WL_CONNECTED) return;
  gUdp.beginPacket(gCfg.udpHost.c_str(), port);
  gUdp.write(reinterpret_cast<const uint8_t*>(payload), len);
  gUdp.endPacket();
}

static void sendToMmi(const char* payload, size_t len, uint32_t nowMs) {
  // The listener can restart on another port without dropping the hotspot.
  if (gMmiPortConfirmed && nowMs - gLastMmiReplyMs >= crec::MMI_REPLY_TTL_MS) {
    gMmiPortConfirmed = false;
  }
  sendUdpRaw(payload, len, gActiveUdpPort);
  // Per Obd.java rc2: until MMI replies with "PORT <nnnnn>", mirror once/sec to the
  // canonical primary+spare port set {base, base-1, base-2} = {49162, 49161, 49160}.
  if (!gMmiPortConfirmed && (nowMs - gLastSpareCopyMs >= 1000U)) {
    gLastSpareCopyMs = nowMs;
    const uint16_t ports[3] = {gCfg.udpPort, static_cast<uint16_t>(gCfg.udpPort - 1),
                               static_cast<uint16_t>(gCfg.udpPort - 2)};
    for (int i = 0; i < 3; ++i) {
      if (ports[i] != gActiveUdpPort) {
        sendUdpRaw(payload, len, ports[i]);
      }
    }
  }
}

static void serviceMmiUdpRx() {
  if (WiFi.status() != WL_CONNECTED) return;
  int pktSize = gUdp.parsePacket();
  if (pktSize <= 0) return;

  IPAddress expectedIp;
  bool ipParsed = expectedIp.fromString(gCfg.udpHost);
  IPAddress senderIp = gUdp.remoteIP();

  char rx[96];
  int n = gUdp.read(rx, sizeof(rx) - 1);
  if (n <= 0) return;
  rx[n] = '\0';

  if (!ipParsed || senderIp != expectedIp || n != pktSize) {
    return;  // Ignore spoofed/unrelated LAN packets
  }
  const uint16_t port = gUdp.remotePort();
  if (port>=gCfg.udpPort-2 && port<=gCfg.udpPort &&
      gPageLease.receive(rx,static_cast<size_t>(n),gBridge.wireSid(),millis())) return;
  if (n >= 9 && n <= 10 && rx[5] != '0' && std::strncmp(rx, "PORT ", 5) == 0) {
    int p=0;
    for (int i=5;i<n;++i) {
      if (rx[i]<'0'||rx[i]>'9') return;
      p=p*10+(rx[i]-'0');
    }
    if (p==port && p >= static_cast<int>(gCfg.udpPort) - 2 && p <= static_cast<int>(gCfg.udpPort)) {
      gLastMmiReplyMs = millis();
      gActiveUdpPort = static_cast<uint16_t>(p);
      gMmiPortConfirmed = true;
      Serial.printf("[UDP] MMI (%s) confirmed port %u\n", senderIp.toString().c_str(),
                    static_cast<unsigned>(gActiveUdpPort));
    }
  }
}

static void serviceWifi(uint32_t nowMs) {
  if (gCfg.wifiSsid.isEmpty()) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (!gWifiWasConnected) {
      gWifiWasConnected = true;
      gActiveUdpPort = gCfg.udpPort;  // Always reset back to primary 49162 on reconnect
      gMmiPortConfirmed = false;
      gLastSpareCopyMs = 0;
      gUdp.begin(MMI_LOCAL_CTRL_PORT);
      Serial.printf("[WIFI] Connected! IP=%s target=%s:%u\n",
                    WiFi.localIP().toString().c_str(), gCfg.udpHost.c_str(),
                    static_cast<unsigned>(gActiveUdpPort));
    }
    serviceMmiUdpRx();
    return;
  }

  if (gWifiWasConnected) {
    gWifiWasConnected = false;
    gPageLease.page=crec::BACKGROUND;
    gActiveUdpPort = gCfg.udpPort;
    gMmiPortConfirmed = false;
    Serial.println("[WIFI] Disconnected, retrying...");
  }

  if (gLastWifiAttemptMs == 0 || (nowMs - gLastWifiAttemptMs) >= 8000U) {
    gLastWifiAttemptMs = nowMs;
    Serial.printf("[WIFI] Connecting to '%s'...\n", gCfg.wifiSsid.c_str());
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(gCfg.wifiSsid.c_str(), gCfg.wifiPass.c_str());
    // Essential stability fix for ESP32-C3 Super Mini compact ceramic antenna
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
  }
}

// ---- BLE Client for Vgate vLinker MC+ ----

static void bleNotifyCallback(BLERemoteCharacteristic* /*chr*/, uint8_t* data, size_t len,
                              bool /*isNotify*/) {
  bool gotPrompt = false;
  portENTER_CRITICAL(&gBleMux);
  for (size_t i = 0; i < len; ++i) {
    char c = static_cast<char>(data[i]);
    if (c == '>') {
      gRxDone = true;
      gotPrompt = true;
    } else if (gRxLen + 1 < sizeof(gRxBuf)) {
      gRxBuf[gRxLen++] = c;
    } else {
      gRxOverflow = true;
    }
  }
  gRxBuf[gRxLen] = '\0';
  portEXIT_CRITICAL(&gBleMux);
  if (gotPrompt && gRxSem) {
    xSemaphoreGive(gRxSem);
  }
}

class VLinkerClientCallbacks : public BLEClientCallbacks {
  void onConnect(BLEClient* /*client*/) override {
    Serial.println("[BLE] GATT connected");
  }
  void onDisconnect(BLEClient* /*client*/) override {
    Serial.println("[BLE] GATT disconnected");
    portENTER_CRITICAL(&gBleMux);
    gBleGen++;
    gBleReady = false;
    gNeedDisconnectNotify = true;
    portEXIT_CRITICAL(&gBleMux);
    if (gRxSem) xSemaphoreGive(gRxSem);
  }
};

static VLinkerClientCallbacks gBleCallbacks;

static void forceBleReconnect(const char* reason) {
  Serial.printf("[BLE] Reconnecting (%s)\n", reason);
  if (traceActive()) Serial.printf("[LINK] reconnect reason=%s free=%lu\n",
      reason,(unsigned long)ESP.getFreeHeap());
  portENTER_CRITICAL(&gBleMux);
  gBleGen++;
  gBleReady = false;
  gNeedDisconnectNotify = true;
  portEXIT_CRITICAL(&gBleMux);
  if (gBleClient && gBleClient->isConnected()) {
    gBleClient->disconnect();
  }
}

static bool transportError(uint32_t gen) {
  if (isBleGenLive(gen) && ++gTransportErrors >= MAX_TRANSPORT_ERRORS)
    forceBleReconnect("repeated ELM transport failures");
  return false;
}

static bool exchangeCmd(const char* cmd, char* replyOut, size_t replyCap, uint32_t expectedGen,
                        uint32_t timeoutMs = ELM_TIMEOUT_MS) {
  if (replyOut && replyCap > 0) replyOut[0] = '\0';
  if (gDrain.pending || !isBleGenLive(expectedGen) || !gWriteChar || !replyOut || replyCap == 0) return false;

  portENTER_CRITICAL(&gBleMux);
  gRxLen = 0;
  gRxBuf[0] = '\0';
  gRxDone = false;
  gRxOverflow = false;
  portEXIT_CRITICAL(&gBleMux);
  xSemaphoreTake(gRxSem, 0);

  const uint32_t started = millis();
  char tx[64];
  int txLen = std::snprintf(tx, sizeof(tx), "%s\r", cmd);
  if (txLen <= 0 || static_cast<size_t>(txLen) >= sizeof(tx)) return false;

  // Chunk writes to negotiated (MTU - 3) so 27-byte multi-DID queries survive 23-byte MTU
  const size_t total = static_cast<size_t>(txLen);
  const size_t chunkMax = gBleWriteChunk >= 20 ? gBleWriteChunk : 20;
  for (size_t off = 0; off < total; off += chunkMax) {
    size_t part = (total - off < chunkMax) ? (total - off) : chunkMax;
    bool wrote = gWriteChar->writeValue(reinterpret_cast<uint8_t*>(tx + off), part, false);
    if (!wrote) {
      // A partial command must never prefix the next request.
      if (off && isBleGenLive(expectedGen)) {
        forceBleReconnect("partial ELM write");
        return false;
      }
      return transportError(expectedGen);
    }
    if (off + part < total) delay(8);
  }

  if (xSemaphoreTake(gRxSem, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) {
    gDrain.timeout(expectedGen,started);
    if (traceActive()) Serial.printf("[POLL] %s timeout %lu ms\n",cmd,(unsigned long)(millis()-started));
    return transportError(expectedGen);
  }
  if (!isBleGenLive(expectedGen)) return false;

  bool done = false;
  bool overflow = false;
  size_t rxLen = 0;
  portENTER_CRITICAL(&gBleMux);
  done = gRxDone;
  overflow = gRxOverflow;
  rxLen = gRxLen;
  if (!overflow && rxLen < replyCap) {
    std::memcpy(replyOut, gRxBuf, rxLen);
    replyOut[rxLen] = '\0';
  }
  portEXIT_CRITICAL(&gBleMux);
  if (!done || overflow || rxLen == 0 || rxLen >= replyCap) {
    replyOut[0] = '\0';
    return transportError(expectedGen);
  }
  gTransportErrors = 0;
  if (traceActive()) Serial.printf("[POLL] %s %lu ms\n",cmd,(unsigned long)(millis()-started));
  return true;
}

// The BLE callback gives the semaphore at the final prompt or disconnect.
// Discard the expired response without parsing it as a new command's OK.
static bool takeLatePrompt() {
  return xSemaphoreTake(gRxSem,0)==pdTRUE;
}

static bool exchangeAtOk(const char* cmd, uint32_t gen, uint32_t timeoutMs = ELM_TIMEOUT_MS) {
  if (timeoutMs < 80U) return false;
  char reply[96] = {0};
  if (!exchangeCmd(cmd, reply, sizeof(reply), gen, timeoutMs)) return false;
  return crec::isAtOkReply(reply, cmd);
}

static bool exchangeBounded(const char* cmd, char* replyOut, size_t replyCap, uint32_t gen,
                            uint32_t deadlineMs, uint32_t reserveMs = RESTORE_RESERVE_MS) {
  uint32_t waitMs = crec::remainingBudgetMs(millis(), deadlineMs, reserveMs, ELM_TIMEOUT_MS);
  if (waitMs < 120U) return false;
  return exchangeCmd(cmd, replyOut, replyCap, gen, waitMs);
}

static bool selectUdsHeader(const char* tx, const char* rx, bool& usedFc, uint32_t gen,
                            uint32_t deadlineMs, bool singleFrame) {
  char cmd[32];
  usedFc = !singleFrame && !(tx[0] == '7' && (tx[1] == 'E' || tx[1] == 'e'));
  auto stepOk = [&](const char* c) {
    uint32_t w = crec::remainingBudgetMs(millis(), deadlineMs, RESTORE_RESERVE_MS, 500U);
    return exchangeAtOk(c, gen, w);
  };
  std::snprintf(cmd, sizeof(cmd), "ATSH %s", tx);
  if (!stepOk(cmd)) return false;
  std::snprintf(cmd, sizeof(cmd), "ATCRA %s", rx);
  if (!stepOk(cmd)) return false;
  if (usedFc) {
    std::snprintf(cmd, sizeof(cmd), "ATFCSH %s", tx);
    if (!stepOk(cmd)) return false;
    if (!stepOk("ATFCSD 300000")) return false;
    if (!stepOk("ATFCSM 1")) return false;
  }
  return true;
}

// The CREC and another ECU both reply to functional Mode 01 queries.
// Keep the physical engine address for Mode 01, UDS and the portal RPM test.
static bool restoreObdHeader(bool usedFc, uint32_t gen, uint32_t deadlineMs) {
  return gHeaderRestore.run(usedFc, gen, deadlineMs, []() { return uint32_t(millis()); },
      [gen](const char* cmd, uint32_t wait) { return exchangeAtOk(cmd, gen, wait); },
      gVehicle->engine.headers);
}

static bool transportReady(uint32_t gen) {
  if (!gDrain.pending) return true;
  const bool prompt=takeLatePrompt();
  if (!isBleGenLive(gen)) return false;
  switch (gDrain.poll(gen,millis(),prompt)) {
    case crec::PromptDrain::Drained:
      ++gLatePrompts;
      if (traceActive()) Serial.println("[LINK] late prompt discarded");
      return true;
    case crec::PromptDrain::Restart:
      ++gMissingPrompts;
      forceBleReconnect("ELM prompt missing after timeout");
      return false;
    default:
      return false;
  }
}

static bool isVLinkerDevice(BLEAdvertisedDevice& dev) {
  if (!gCfg.bleAddr.isEmpty()) {
    return dev.getAddress().toString().equalsIgnoreCase(gCfg.bleAddr);
  }
  String name = dev.getName();
  if (name.startsWith("vLinker") || name.startsWith("Vgate") || name.startsWith("IOS-Vlink")) {
    return true;
  }
  if (dev.haveServiceUUID() && dev.isAdvertisingService(BLEUUID(VLINK_SVC_UUID))) {
    return true;
  }
  return false;
}

// Arduino-ESP32 3.3.5 NimBLE uses address.getType() and a fixed 30 s
// timeout, ignoring both corresponding arguments of BLEClient::connect.
// This bridge has only one outstanding GAP connection at a time.
#if defined(CONFIG_NIMBLE_ENABLED)
static esp_timer_handle_t gConnectTimer = nullptr;
static void cancelPendingConnect(void*) {
  if (ble_gap_conn_active()) ble_gap_conn_cancel();
}
#endif

static bool connectVLinker() {
  String targetAddr = gCachedBleAddr;
  uint8_t targetType = gCachedBleAddrType;

  if (targetAddr.isEmpty()) {
    portalPhase("scanning");
    Serial.println("[BLE] Scanning for vLinker MC+...");
    BLEScan* scan = BLEDevice::getScan();
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(80);
    BLEScanResults* results = scan->start(3, false);
    if (results) {
      int count = results->getCount();
      for (int i = 0; i < count; ++i) {
        BLEAdvertisedDevice dev = results->getDevice(i);
        if (isVLinkerDevice(dev)) {
          targetAddr = dev.getAddress().toString();
          targetType = dev.getAddressType();
          Serial.printf("[BLE] Found '%s' (%s)\n", dev.getName().c_str(), targetAddr.c_str());
          break;
        }
      }
    }
    scan->clearResults();
  }

  if (targetAddr.isEmpty()) {
    portalPhase("missing");
    Serial.println("[BLE] Adapter not found yet");
    return false;
  }

  if (!gBleClient) {
    gBleClient = BLEDevice::createClient();
    gBleClient->setClientCallbacks(&gBleCallbacks);
  }

  if (digitalRead(PIN_BOOT) == LOW) return false;
  Serial.printf("[BLE] Connecting to %s type=%u\n", targetAddr.c_str(), unsigned(targetType));
  portalPhase("connecting");
  const uint32_t started = millis();
#if defined(CONFIG_NIMBLE_ENABLED)
  BLEAddress peer(targetAddr, targetType);
  if (gConnectTimer) esp_timer_start_once(gConnectTimer, 5000000ULL);
#else
  BLEAddress peer(targetAddr);
#endif
  const bool connected = gBleClient->connect(peer, targetType, 5000U);
#if defined(CONFIG_NIMBLE_ENABLED)
  if (gConnectTimer) esp_timer_stop(gConnectTimer);
#endif
  if (!connected) {
    portalPhase("failed");
    Serial.printf("[BLE] Connect failed after %lu ms; clearing cached address\n",
                  static_cast<unsigned long>(millis() - started));
    gCachedBleAddr = "";
    return false;
  }

  portalPhase("init");
#if !defined(CONFIG_NIMBLE_ENABLED)
  gBleClient->setMTU(128);
#endif
  uint16_t mtu = gBleClient->getMTU();
  gBleWriteChunk = (mtu > 23) ? static_cast<uint16_t>(mtu - 3) : 20;
  Serial.printf("[BLE] Negotiated MTU=%u (write chunk=%u)\n",
                static_cast<unsigned>(mtu), static_cast<unsigned>(gBleWriteChunk));

  // NimBLE retains discovered services across disconnects. Never reuse a
  // partial cache (or handles from an earlier connection to another device).
  gNotifyChar = nullptr;
  gWriteChar = nullptr;
  BLERemoteService* svc = nullptr;
  for (int attempt = 0; attempt < 2 && gBleClient->isConnected(); ++attempt) {
    if (attempt) delay(250);
    if (!gBleClient->isConnected()) break;
    auto* services = gBleClient->getServices();
    if (!services) continue;
    auto it = services->find(VLINK_SVC_UUID);
    if (it != services->end()) {
      svc = it->second;
      break;
    }
    Serial.printf("[BLE] Discovery attempt %d: %u services, no 18F0\n",
                  attempt + 1, static_cast<unsigned>(services->size()));
  }
  if (!svc) {
    portalPhase("rejected");
    Serial.println("[BLE] GATT service 0x18F0 missing");
    gBleClient->disconnect();
    gCachedBleAddr = "";
    return false;
  }

  gNotifyChar = svc->getCharacteristic(BLEUUID(VLINK_NOTIFY_UUID));
  gWriteChar = svc->getCharacteristic(BLEUUID(VLINK_WRITE_UUID));
  if (!gNotifyChar || !gWriteChar || !gNotifyChar->canNotify()) {
    portalPhase("rejected");
    Serial.println("[BLE] GATT chars 0x2AF0/0x2AF1 missing or notify unsupported");
    gBleClient->disconnect();
    gCachedBleAddr = "";
    return false;
  }

  gCachedBleAddr = targetAddr;
  gCachedBleAddrType = targetType;

  uint32_t gen = 0;
  portENTER_CRITICAL(&gBleMux);
  gBleGen++;
  gen = gBleGen;
  gBleReady = true;
  gNeedDisconnectNotify = false;
  portEXIT_CRITICAL(&gBleMux);

  gNotifyChar->registerForNotify(bleNotifyCallback);
#if defined(CONFIG_NIMBLE_ENABLED)
  // Ask for 12.5..15 ms. A rejected update leaves the negotiated defaults.
  ble_gap_upd_params params = {};
  params.itvl_min=10;
  params.itvl_max=12;
  params.supervision_timeout=400;
  int intervalRc=ble_gap_update_params(gBleClient->getConnId(), &params);
  Serial.printf("[BLE] Short interval request rc=%d\n",intervalRc);
#endif

  gDrain={};  // New BLE connection. Never inherit a stale prompt deadline.
  // Strict ATZ + AT config verification
  char reply[128] = {0};
  if (!exchangeCmd("ATZ", reply, sizeof(reply), gen, ELM_INIT_TIMEOUT_MS)) {
    Serial.println("[BLE] ATZ failed (write error or timeout)");
    portalPhase("rejected");
    forceBleReconnect("ATZ no reply");
    return false;
  }
  if (!crec::isAtzReply(reply)) {
    Serial.printf("[BLE] ATZ rejected unexpected banner: '%s'\n", reply);
    portalPhase("rejected");
    forceBleReconnect("ATZ bad banner");
    return false;
  }
  delay(200);

  const char* const INIT_OK_CMDS[] = {"ATE0", "ATL0", "ATS0", "ATH0", "ATCAF1", "ATSP6",
                                             gVehicle->engine.headers.tx, gVehicle->engine.headers.rx};
  for (size_t i = 0; i < sizeof(INIT_OK_CMDS) / sizeof(INIT_OK_CMDS[0]); ++i) {
    if (!exchangeAtOk(INIT_OK_CMDS[i], gen, ELM_INIT_TIMEOUT_MS)) {
      Serial.printf("[BLE] Init command %s did not return OK\n", INIT_OK_CMDS[i]);
      portalPhase("rejected");
      forceBleReconnect("AT init failed");
      return false;
    }
    delay(25);
  }

#if defined(CONFIG_NIMBLE_ENABLED)
  ble_gap_conn_desc info = {};
  if (ble_gap_conn_find(gBleClient->getConnId(), &info)==0)
    Serial.printf("[BLE] Link interval %u us\n", unsigned(info.conn_itvl)*1250U);
#endif
  resetPollTimers();
  gNeedObdReset = false;
  if (!isBleGenLive(gen)) return false;
  if (gPortalMode) return true;  // No new trip or UDP output for a diagnostic check.
  gBridge.startNewSession();
  Serial.printf("[BLE] vLinker ready! New session sid=%lld\n",
                static_cast<long long>(gBridge.wireSid()));
  return true;
}

// Runs only in AP mode and owns all BLE exchanges until reboot. Slow scans
// and ELM timeouts must not stall HTTP or the five-minute portal timer.
static void portalBleTask(void*) {
  for (;;) {
    portENTER_CRITICAL(&gBleMux);
    uint32_t viewed = gLastPortalView;
    bool ready = gBleReady;
    uint32_t gen = gBleGen;
    portEXIT_CRITICAL(&gBleMux);
    // Give the phone time to join the AP without dropping an existing link.
    if (viewed == 0 && millis() - gPortalStartedMs < 30000U) {
      delay(150);
      continue;
    }
    if (viewed == 0 || millis() - viewed >= 10000U) {
      if (ready) forceBleReconnect("portal idle");
      portalPhase("idle");
      delay(200);
      continue;
    }
    if (!ready) {
      if (!connectVLinker()) delay(1500);
      continue;
    }

    if (!transportReady(gen)) {
      delay(20);
      continue;
    }
    if (gNeedObdReset) {
      if (!restoreObdHeader(true, gen, millis() + TICK_BUDGET_MS)) {
        forceBleReconnect("portal header reset failed");
        continue;
      }
      gNeedObdReset = false;
    }
    const uint32_t start = millis();
    char reply[256] = {};
    int32_t rpm = -1;
    const auto& channel=gVehicle->engine.reads[0];
    char cmd[7];
    if (!crec::engineCommand(channel,cmd) || !exchangeCmd(cmd,reply,sizeof(reply),gen) ||
        !crec::decodeEngineRead(channel,reply,rpm))
      rpm = -1;
    const uint32_t now = millis();
    portENTER_CRITICAL(&gBleMux);
    if (gBleReady && gBleGen == gen) gPortalStatus.record(gen, rpm, now);
    else gPortalStatus.transition("lost");
    portEXIT_CRITICAL(&gBleMux);
    uint32_t elapsed = now - start;
    delay(elapsed < 500U ? 500U - elapsed : 20U);
  }
}

// ---- Flush helper (called after fast block AND after slow block) ----

static void flushMmiFrames(uint32_t expectedGen) {
  if (!isBleGenLive(expectedGen)) return;
  uint32_t sendMs = millis();
  char pkt[512];  // Matches the MMI receive buffer, including k1..k6.
  size_t cmdLen = gBridge.buildCmd1(sendMs, pkt, sizeof(pkt), gPageLease.active(sendMs)==crec::HIGHWAY);
  if (cmdLen > 0) {
    sendToMmi(pkt, cmdLen, sendMs);
    if (traceActive()) Serial.printf("[DATA] %lu %s\n", static_cast<unsigned long>(sendMs), pkt);
  }
  if (gBridge.tripReportDue(sendMs, gLastTripSendMs)) {
    char tripPkt[256];
    size_t tripLen = gBridge.buildTrip1(tripPkt, sizeof(tripPkt));
    if (tripLen > 0) {
      gLastTripSendMs = sendMs;
      sendToMmi(tripPkt, tripLen, sendMs);
      if (traceActive()) {
        const char* totals = std::strstr(tripPkt," dist=");
        Serial.printf("[TRIP] %lu id=%ld cover=%u%%%s\n", (unsigned long)sendMs,
                      (long)gBridge.tripId(), gBridge.fuelCoveragePct(), totals ? totals : "");
      }
    }
  }
}

static bool canContinueTick(uint32_t gen, uint32_t deadlineMs, uint32_t reserveMs = RESTORE_RESERVE_MS) {
  return !gDrain.pending && isBleGenLive(gen) &&
         crec::remainingBudgetMs(millis(), deadlineMs, reserveMs, ELM_TIMEOUT_MS) >= 120U;
}

static bool baroReady(uint32_t now) {
  return gHasBaro && now - gBaroSeenMs <= BARO_MAX_AGE_MS;
}

static void publishBoost(float mapKpa, uint32_t t) {
  if (baroReady(t)) {
    // Retain tenths of a kPa until the final rounding step.
    const int32_t delta = std::lround(mapKpa * 10.0f) - std::lround(gBaroKpa * 10.0f);
    gBridge.setSample(crec::SIG_BST, (delta + (delta < 0 ? -50 : 50)) / 100, t);
    gBridge.setSample(crec::SIG_BSTC, (delta + (delta < 0 ? -5 : 5)) / 10, t);
    gBridge.noteBoostMaxDeciKpa(delta);
  }
}

static bool slowDue(uint32_t now) {
  return (gVehicle->dl501 && pollDue(POLL_TCU,now)) ||
         (gVehicle->sportDiff && pollDue(POLL_DIFF,now)) ||
         (gVehicle->airSuspension && pollDue(POLL_AIR,now));
}

// Called only on an already successful 7E1/7E9 visit. TEMPS keeps
// page ID ENGINE for compatibility. The fluid reading always comes first.
static void pollTcuModuleTemp(uint32_t gen, uint32_t deadlineMs) {
  const uint32_t now = millis();
  if (gPageLease.active(now) != crec::ENGINE || !pollDue(POLL_TCU_TEMP, now)) return;
  const uint32_t budget = crec::remainingBudgetMs(now, deadlineMs, RESTORE_RESERVE_MS, 450U);
  if (budget < 300U || !isBleGenLive(gen)) return;
  int32_t temp = 0;
  char reply[96] = {};
  if (exchangeCmd(crec::TCU_TEMP_QUERY, reply, sizeof(reply), gen, budget) &&
      isBleGenLive(gen) && crec::decodeUdsTcuModuleTempC(reply, temp)) {
    gBridge.setSample(crec::SIG_TCU_TEMP, temp, millis());
    schedulePoll(POLL_TCU_TEMP, millis(), 6000U);
  } else {
    gBridge.invalidateTcuTemp();
    schedulePoll(POLL_TCU_TEMP, millis(), 30000U);
  }
}

#ifndef CREC_DISABLE_HISTORY
// Low-priority, read-only, same 7E1/7E9 visit. Leave time to restore 7E0.
static void pollDriveLog(uint32_t gen, uint32_t deadlineMs) {
  gDriveLog.clear();
  const uint32_t start = millis();
  if (!gLogQueue || !isBleGenLive(gen)) return;
  if (gDriveGroup) {
    const uint32_t wait=crec::remainingBudgetMs(start,deadlineMs,RESTORE_RESERVE_MS,500U);
    if (wait<350U) return;
    char raw[96]={};
    if (exchangeCmd(crec::DRIVE_QUERY,raw,sizeof(raw),gen,wait) && isBleGenLive(gen) &&
        gDriveLog.captureGroup(raw,gen,start,millis())) {
      if (traceActive()) Serial.printf("[DRIVE] selector/profile/program=%03X\n",
                                      unsigned(gDriveLog.word & 0xFFFU));
    } else if (isBleGenLive(gen)) {
      // No burst of retries. This is an optional log observation, not ATF.
      gDriveGroup=false;
      if (traceActive()) Serial.println("[DRIVE] group failed, using singles next visit");
    }
    return;
  }
  if (crec::remainingBudgetMs(start,deadlineMs,RESTORE_RESERVE_MS,900U)<750U) return;
  const char* cmds[]={"22210E","221035","22103B"};
  char replies[3][64] = {};
  for (unsigned i=0;i<3;++i) {
    const uint32_t wait = crec::remainingBudgetMs(millis(),deadlineMs,RESTORE_RESERVE_MS,350U);
    if (wait<230U || !isBleGenLive(gen) ||
        !exchangeCmd(cmds[i],replies[i],sizeof(replies[i]),gen,wait)) return;
    uint8_t bytes[4];
    const char* prefixes[]={"62210E","621035","62103B"};
    if (crec::parseHexBytes(replies[i],prefixes[i],bytes,sizeof(bytes))!=4) return;
  }
  if (isBleGenLive(gen) && gDriveLog.capture(replies[0],replies[1],replies[2],gen,start,millis())
      && traceActive()) {
    Serial.printf("[DRIVE] selector/profile/program=%03X\n",unsigned(gDriveLog.word & 0xFFFU));
  }
}
#endif

static void pollSecondary(uint32_t gen, uint32_t deadlineMs, const crec::Profile* profile) {
  char reply[256] = {};
  // At most one secondary ECU, including header restoration.
  uint32_t nowMs = millis();
  for (uint8_t step = 0; step < 3; ++step) {
    uint8_t which = static_cast<uint8_t>((gSlowRoundRobin + step) % 3);
    if (which == 0 && gVehicle->dl501 && pollDue(POLL_TCU, nowMs)) {
      gSlowRoundRobin = 1;
      bool fc = false;
      // A missed visit can otherwise leave ATF stale for another full
      // backoff. Shorten only the late retry, never the healthy interval.
      const uint32_t age = gBridge.ageMs(crec::SIG_GBX,nowMs);
      const uint32_t retryMs = profile && age!=UINT32_MAX && age>=13000U ? 1500U : 4000U;
      if (selectUdsHeader("7E1", "7E9", fc, gen, deadlineMs, false)) {
        int32_t gbx = 0;
        if (canContinueTick(gen, deadlineMs) &&
            exchangeBounded(crec::ATF_QUERY, reply, sizeof(reply), gen, deadlineMs) &&
            crec::decodeUdsTcuOilTempC(reply, gbx)) {
          uint32_t t = millis();
          gBridge.setSample(crec::SIG_GBX, gbx, t);
          gBridge.noteGbxMax(gbx);
          schedulePoll(POLL_TCU, t, profile ? profile->gearbox : 6000U);
          if (profile) pollTcuModuleTemp(gen, deadlineMs);
#ifndef CREC_DISABLE_HISTORY
          if (profile) pollDriveLog(gen, deadlineMs);
#endif
        } else {
          schedulePoll(POLL_TCU, millis(), retryMs);
        }
        if (isBleGenLive(gen) && !restoreObdHeader(fc, gen, deadlineMs)) gNeedObdReset = true;
      } else {
        gNeedObdReset = true;
        schedulePoll(POLL_TCU, millis(), retryMs);
      }
      break;
    } else if (which == 1 && gVehicle->sportDiff && pollDue(POLL_DIFF, nowMs)) {
      gSlowRoundRobin = 2;
      bool fc = false;
      const bool grouped = profile && gDiffGroup;
      if (selectUdsHeader("71D", "787", fc, gen, deadlineMs, grouped)) {
        bool ok1 = false, ok2 = false;
        int32_t t1 = -100, t2 = -100;
        if (grouped && canContinueTick(gen, deadlineMs)) {
          uint32_t wait=crec::remainingBudgetMs(millis(),deadlineMs,RESTORE_RESERVE_MS,500U);
          ok1=exchangeCmd(crec::DIFF_QUERY,reply,sizeof(reply),gen,wait) &&
              isBleGenLive(gen) && crec::decodeDiffGroup(reply,t1);
          if (!ok1) {
            gDiffGroup=false;
            if (traceActive()) Serial.println("[DIFF] group failed, using single requests");
          }
        }
        const bool singles = !ok1;
        if (singles && canContinueTick(gen, deadlineMs) &&
            exchangeBounded("222B03", reply, sizeof(reply), gen, deadlineMs)) {
          ok1 = crec::decodeUdsSportdiffSensor(reply, "622B03", t1);
        }
        if (singles && canContinueTick(gen, deadlineMs) &&
            exchangeBounded("222B04", reply, sizeof(reply), gen, deadlineMs)) {
          ok2 = crec::decodeUdsSportdiffSensor(reply, "622B04", t2);
        }
        if (ok1 || ok2) {
          int32_t diffMax = (ok1 && ok2) ? (t1 > t2 ? t1 : t2) : (ok1 ? t1 : t2);
          uint32_t t = millis();
          gBridge.setSample(crec::SIG_DIFF, diffMax, t);
          schedulePoll(POLL_DIFF, t, profile ? profile->diff : 10000U);
        } else {
          schedulePoll(POLL_DIFF, millis(), 6000U);
        }
        if (isBleGenLive(gen) && !restoreObdHeader(fc, gen, deadlineMs)) gNeedObdReset = true;
      } else {
        gNeedObdReset = true;
        schedulePoll(POLL_DIFF, millis(), 6000U);
      }
      break;
    } else if (which == 2 && gVehicle->airSuspension && pollDue(POLL_AIR, nowMs)) {
      gSlowRoundRobin = 0;
      bool fc = false;
      if (selectUdsHeader("755", "7BF", fc, gen, deadlineMs, false)) {
        bool gotAny = false;
        if (profile && gAirGroup.available(millis()) && canContinueTick(gen,deadlineMs)) {
          crec::RideSample ride{};
          gotAny=exchangeBounded(crec::AIR_QUERY,reply,sizeof(reply),gen,deadlineMs) &&
                 isBleGenLive(gen) && crec::publishAirGroup(gBridge,reply,millis(),&ride,&gRideFilter);
          if (gotAny) gAirGroup.accepted();
          if (gotAny && traceActive()) {
            Serial.printf("[LEVEL] ms=%lu selection=%u front=%u rear=%u level=%ld\n",
                (unsigned long)millis(), unsigned(ride.selection), unsigned(ride.front),
                unsigned(ride.rear), (long)(ride.level==INT32_MIN ? -1 : ride.level));
          }
          if (!gotAny) {
            gAirGroup.rejected(millis());
            gRideFilter={};
            gBridge.setOptional(crec::SIG_LEVEL,INT32_MIN,millis());
            if (traceActive()) Serial.println("[AIR] using single requests");
          }
        }
        bool traceFlags=gotAny && gTraceAir && gAirFlagsSupported;
        if (!gotAny) {
          gBellowsMonitor={};
          gBridge.setOptional(crec::SIG_AIR_LOW,INT32_MIN,millis());
        }
        if (!gotAny && isBleGenLive(gen)) {
          if (canContinueTick(gen, deadlineMs) &&
              exchangeBounded("222BAE", reply, sizeof(reply), gen, deadlineMs)) {
            int32_t airp = 0;
            if (crec::decodeUdsAirAccDeciBar(reply, airp)) {
              gBridge.setSample(crec::SIG_AIRP, airp, millis());
              gotAny = true;
            }
          }
          if (canContinueTick(gen, deadlineMs) &&
              exchangeBounded("222B84", reply, sizeof(reply), gen, deadlineMs)) {
            int32_t airt = 0;
            if (crec::decodeUdsAirCompTempC(reply, airt)) {
              gBridge.setSample(crec::SIG_AIRT, airt, millis());
              gotAny = true;
            }
          }
        } else if (gotAny && (!gBellowsLast || millis()-gBellowsLast>=crec::BellowsMonitor::PERIOD) &&
                   crec::remainingBudgetMs(millis(),deadlineMs,RESTORE_RESERVE_MS,500U)>=450U) {
          // Reuse this header visit and skip rather than delay primary readings.
          gBellowsLast=millis();
          gBellowsValid=exchangeCmd(crec::BELLOWS_QUERY,reply,sizeof(reply),gen,400U) &&
              isBleGenLive(gen) && crec::parseBellows(reply,gBellows);
          traceFlags=traceFlags && gBellowsValid;
          const int32_t lowMask=gBellowsMonitor.update(gBellowsValid ? gBellows : nullptr,gBellowsLast);
          gBridge.setOptional(crec::SIG_AIR_LOW,lowMask,millis());
          if (traceActive()) printBellows();
        }
        // Optional observation only. Keep the header restore budget and never
        // substitute a candidate flag for a pressure or compressor reading.
        if (traceFlags && traceActive() && isBleGenLive(gen) &&
            crec::remainingBudgetMs(millis(),deadlineMs,RESTORE_RESERVE_MS,500U)>=450U) {
          uint8_t a=0, b=0;
          if (exchangeCmd(crec::AIR_FLAGS_QUERY,reply,sizeof(reply),gen,400U) &&
              isBleGenLive(gen) && crec::parseAirFlags(reply,a,b)) {
            Serial.printf("[AIR] ms=%lu 2B89=%02X 2BAF=%02X\n",
                          (unsigned long)millis(),unsigned(a),unsigned(b));
          } else {
            gAirFlagsSupported=false;
            Serial.println("[AIR] flags unavailable until reconnect");
          }
        }
        schedulePoll(POLL_AIR, millis(), gotAny ? (profile ? profile->air : 12000U) : 6000U);
        if (isBleGenLive(gen) && !restoreObdHeader(fc, gen, deadlineMs)) gNeedObdReset = true;
      } else {
        gNeedObdReset = true;
        schedulePoll(POLL_AIR, millis(), 6000U);
      }
      break;
    }
  }

  flushMmiFrames(gen);
}

static void groupFallback(const char* name) {
  gFallback=true;
  gFallbackAt=millis();
  gMotionErrors=gTempErrors=0;
  Serial.printf("[PAGE] %s failed, single queries for 15s\n",name);
}

// Primary reads keep PID 34 even when no optional PID is supported.
static void pollSport(uint32_t gen, uint32_t start, uint8_t extra) {
  if (!extra && !gSport.mapped && !gSport.try1D && !gSport.next[0]) extra=0x13;
  const bool bankProbe=!extra && gSport.initialBanks;
  crec::SportQuery q;
  if (extra) q.add(extra);
  else if (bankProbe) q=gSport.bankProbe();
  else {
    gSport.checkRecovery(start);
    q=gSport.primary();
  }
  char cmd[19], reply[192] = {};
  q.command(cmd);
  const bool received=exchangeCmd(cmd,reply,sizeof(reply),gen,extra ? 550U : ELM_TIMEOUT_MS);
  if (!isBleGenLive(gen)) return;
  const uint32_t t=millis();
  const int32_t baro=baroReady(t) ? std::lround(gBaroKpa) : 0;
  crec::SportValues v;
  const bool decoded=received && crec::decodeSport(reply,q,baro,v);
  if (bankProbe) {
    if (!decoded || v.bank1==INT32_MIN) {
      schedulePoll(POLL_LAMBDA,t,100U);
      return;
    }
    gSport.record(gSport.bankPid,nullptr,v.bank2!=INT32_MIN,t);
    gSport.record(0x44,nullptr,v.lambdaTarget!=INT32_MIN,t);
  }
  if (extra) {
    const bool valid=decoded && (v.bank2!=INT32_MIN || v.lambdaTarget!=INT32_MIN ||
                                 v.boostTarget!=INT32_MIN);
    gSport.record(extra,received ? reply : "",valid,t);
    schedulePoll(POLL_SPORT_EXTRA,start,350U);
    if (traceActive()) {
      if (extra==0x13 || extra==0x1D)
        Serial.printf("[SPORT] %s mapped=%d bankPID=%02X\n",cmd,int(gSport.mapped),unsigned(gSport.bankPid));
      else if (extra==0x70 && gSport.noBoostTarget)
        Serial.println("[SPORT] PID 70 has no commanded pressure, skipping until reconnect");
      else Serial.printf("[SPORT] %s valid=%d\n",cmd,int(valid));
    }
  } else if (q.count>1 && (!decoded || v.bank1==INT32_MIN)) {
    // A bad group never refreshes old readings or marks the main ECU offline.
    gSport.rejectGroup(t);
    schedulePoll(POLL_LAMBDA,t,100U);
    if (traceActive()) Serial.printf("[SPORT] group rejected, next=%s\n", !gSport.grouped ? "single" : gSport.useUds ? "UDS" : "Mode 01");
    return;
  } else {
    if (q.count>1) gSport.acceptGroup();
    gBridge.setOptional(crec::SIG_LAMBDA,v.bank1,t);
    if (v.bank1==INT32_MIN) schedulePoll(POLL_LAMBDA,t,5000U);
    else schedulePoll(POLL_LAMBDA,start,1000U);
  }
  for (unsigned i=0;i<q.count;++i) {
    switch (q.pid[i]) {
      case 0x36: case 0x38: gBridge.setOptional(crec::SIG_LAMBDA2,v.bank2,t); break;
      case 0x44: gBridge.setOptional(crec::SIG_LAMBDA_REQ,v.lambdaTarget,t); break;
      case 0x70: gBridge.setOptional(crec::SIG_BOOST_REQ,v.boostTarget,t); break;
    }
  }
}

static void pollKnock(uint32_t gen, uint32_t start, uint32_t period,
                      char* reply, size_t capacity) {
  if (exchangeCmd(crec::KNOCK_QUERY,reply,capacity,gen) &&
      isBleGenLive(gen) && gBridge.updateKnock(reply,millis())) {
    schedulePoll(POLL_KNOCK,start,period);
  } else schedulePoll(POLL_KNOCK,millis(),600U);
}

static bool logInputs() {
#ifndef CREC_DISABLE_HISTORY
  if (gLogQueue) return true;
#endif
  return traceActive();
}

static void recordInputs(crec::DriverInputs pair, uint32_t gen, uint32_t now, bool fast) {
  gInputs=pair;
  gInputsAt=now;
  gInputsGen=gen;
  gInputsValid=true;
  if (traceActive()) {
    const unsigned p=crec::DriverInputs::tenthsPct(pair.pedal);
    const unsigned t=crec::DriverInputs::tenthsPct(pair.throttle);
    Serial.printf("[INPUT] ms=%lu group=%s pedal_d_pct=%u.%u throttle_pct=%u.%u raw=%02X%02X\n",
        (unsigned long)now,fast?"motion":"temp",p/10,p%10,t/10,t%10,
        unsigned(pair.pedal),unsigned(pair.throttle));
  }
}

// One group per turn. Return to the Wi-Fi and button handlers between groups.
// Never start the next request with a secondary ECU header still selected.
static bool groupTick(uint32_t gen) {
  const uint32_t start = millis();
  const crec::Page page=gPageLease.active(start);
  const crec::Profile& profile=crec::PROFILES[page];
  if (gPage!=page) {
    if (page!=crec::SPORT && page!=crec::AIR)
      gBridge.setOptional(crec::SIG_CLUTCH,INT32_MIN,start);
    if (page!=crec::SPORT) gBridge.clearSport();
    else gNextPollMs[POLL_LAMBDA]=0;
    gPage=page;
    gMotionClock = {};
    if (gBridge.ageMs(crec::SIG_OIL,start)>=profile.temperatures) gTemperatureClock = {};
    gSlowPending=false;
    gLastWasMotion=false;
    // Keep the original wait budget across page changes.
    if (page==crec::START || page==crec::ENGINE) {
      gNextPollMs[POLL_DIFF]=crec::visibleDeadline(start,gNextPollMs[POLL_DIFF],
          gBridge.ageMs(crec::SIG_DIFF,start),profile.diff);
      const bool needModule = page==crec::ENGINE && pollDue(POLL_TCU_TEMP,start)
          && gBridge.ageMs(crec::SIG_GBX,start)!=UINT32_MAX;
      gNextPollMs[POLL_TCU]=needModule ? 0 : crec::visibleDeadline(start,gNextPollMs[POLL_TCU],
          gBridge.ageMs(crec::SIG_GBX,start),profile.gearbox);
    }
    if (page==crec::HIGHWAY) {
      gNextPollMs[POLL_AIR]=crec::visibleDeadline(start,gNextPollMs[POLL_AIR],
          std::max(gBridge.ageMs(crec::SIG_AIRP,start),gBridge.ageMs(crec::SIG_AIRT,start)),
          profile.air);
    }
    if (page==crec::AIR) {  // legacy page 4 = STAGE 2
      gNextPollMs[POLL_KNOCK]=crec::visibleDeadline(start,gNextPollMs[POLL_KNOCK],
          gBridge.ageMs(crec::SIG_KNK,start),profile.knock);
    }
    Serial.printf("[PAGE] %u fast=%u temp=%u ms\n",unsigned(page),unsigned(profile.fast),unsigned(profile.temperatures));
  }
  if (gFallback) {
    if (start-gFallbackAt < 15000U) return false;
    gFallback=false;
    gMotionClock = {};
    gTemperatureClock = {};
  }
  char reply[256] = {};
  bool motion = gMotionClock.due(start);
  bool temperatures = gTemperatureClock.due(start);
  const bool lambdaDue = page==crec::SPORT && pollDue(POLL_LAMBDA,start);
  const bool auxDue = pollDue(POLL_AUX,start) && slowDue(start);
  if (!auxDue) gAuxWaitingSince = 0;
  else if (!gAuxWaitingSince) gAuxWaitingSince = start;
  const bool auxiliary = auxDue && gTemperatureClock.remaining(start)>700U;
  const bool knockDue = pollDue(POLL_KNOCK,start);
  const uint8_t extra = page==crec::SPORT && !lambdaDue && !temperatures && !knockDue &&
      !auxDue && pollDue(POLL_SPORT_EXTRA,start) && gBridge.ageMs(crec::SIG_RPM,start)<550U &&
      gBridge.ageMs(crec::SIG_LAMBDA,start)<1400U ? gSport.spare(start,baroReady(start)) : 0;
  const bool backgroundDue = extra || lambdaDue || temperatures || knockDue || pollDue(POLL_BARO,start) || auxiliary;

  // Stage a secondary ECU visit with fresh short-lived readings. Bound the
  // wait even when a slow BLE connection keeps every primary group due.
  const uint32_t motionAge = gBridge.ageMs(crec::SIG_RPM,start);
  const uint32_t knockAge = gBridge.ageMs(crec::SIG_KNK,start);
  const uint32_t lambdaAge = gBridge.ageMs(crec::SIG_LAMBDA,start);
  const uint32_t oilAge = gBridge.ageMs(crec::SIG_OIL,start);
  const uint32_t gbxAge = gBridge.ageMs(crec::SIG_GBX,start);
  const bool sport = page == crec::SPORT;
  const bool delayed = auxDue && start-gAuxWaitingSince >= 2000U;
  const bool fresh = motionAge < 700U && (!sport || (lambdaAge < 780U && knockAge < 1400U));
  // Late gearbox reads get the next visit before their 22 s TTL.
  const bool gearboxFirst = auxDue && pollDue(POLL_TCU,start) && motionAge<600U
      && gbxAge>=16000U && (sport || gbxAge!=UINT32_MAX);
  // Give HIGHWAY a chance to refresh LVL before the MMI expires it at
  // 15 s. Do not preempt the ATF deadline or reorder first acquisitions.
  const uint32_t airAge=gBridge.ageMs(crec::SIG_AIRP,start);
  const bool airFirst = auxDue && page==crec::HIGHWAY && gAirGroup.available(start) && pollDue(POLL_AIR,start)
      && motionAge<350U && airAge!=UINT32_MAX && airAge>=12000U;
  if (gearboxFirst) gSlowRoundRobin=0;
  else if (airFirst) gSlowRoundRobin=2;
  bool visit = gearboxFirst || airFirst || (auxiliary && fresh) || (delayed && motionAge<800U);

  // The ATF deadline and the two-second limit take precedence over preparation.
  if (auxDue && !gearboxFirst && !delayed) {
    const auto next = crec::beforeVisit(page,visit,knockDue,motionAge,knockAge,lambdaAge,oilAge);
    if (next==crec::BeforeVisit::Knock || next==crec::BeforeVisit::Lambda) {
      gLastWasMotion=false;
      if (next==crec::BeforeVisit::Knock) pollKnock(gen,start,profile.knock,reply,sizeof(reply));
      else pollSport(gen,start,0);
      flushMmiFrames(gen);
      return true;
    }
    if (next==crec::BeforeVisit::Motion) {
      gLastWasMotion=false;
      motion=true;
      visit=false;
    } else if (next==crec::BeforeVisit::Visit) {
      visit=true;
    }
  }
  if (visit) {
    gAuxWaitingSince = 0;
    gLastWasMotion = false;
    pollSecondary(gen,start+TICK_BUDGET_MS,&profile);
    schedulePoll(POLL_AUX,millis(),800U);
    return true;
  }
  // Alternate short requests as their expiry approaches. The normal
  // retry deadlines still apply to missing or unsupported channels.
  const bool thermalFresh = oilAge<5100U;
  // After the visit, take the earliest expiry first. Knock lives 1 s
  // longer than lambda; keep 50 ms in reserve for scheduling jitter.
  const bool lambdaFirst = lambdaDue && thermalFresh && lambdaAge!=UINT32_MAX &&
      lambdaAge>=1650U && lambdaAge>motionAge && motionAge<2400U && knockAge<lambdaAge+950U;
  const bool urgent = motionAge<1700U && thermalFresh;
  if (!lambdaFirst && urgent && knockDue && knockAge >= 2300U) {
    motion = false;
    temperatures = false;
  } else if (lambdaFirst || (lambdaDue && urgent && (lambdaAge >= 1650U || auxiliary))) {
    gLastWasMotion=false;
    pollSport(gen,start,0);
    flushMmiFrames(gen);
    return true;
  }
  if (motion && (!gLastWasMotion || !backgroundDue)) {
    gMotionClock.start(start,profile.fast);
    gLastWasMotion=true;
    crec::MotionSample v;
    const bool highway = page==crec::HIGHWAY && gHighwayGroup.available(start);
    const bool clutch = (page==crec::SPORT || page==crec::AIR) && gClutchGroup.available(start);
    const crec::MotionGroup group=highway ? crec::MotionGroup::Highway :
        clutch ? crec::MotionGroup::Clutch : crec::MotionGroup::Base;
    auto& inputGroup=gInputMotion[unsigned(group)];
    const bool inputs=logInputs() && inputGroup.available();
    gUseTempInputs=inputGroup.disabled();
    const char* query=crec::motionQuery(group);
    char extended[35];
    if (inputs) {
      std::snprintf(extended,sizeof(extended),"%sF449F411",query);
      query=extended;
    }
    crec::DriverInputs pair{};
    const bool received=exchangeCmd(query, reply, sizeof(reply), gen);
    const bool parsed=received && crec::parseMotion(reply,v,group,inputs ? &pair : nullptr);
    if (parsed && isBleGenLive(gen)) {
      gMotionErrors=0;
      if (clutch) gClutchGroup.accepted();
      if (highway) gHighwayGroup.accepted();
      uint32_t t=millis();
      if (inputs) {
        inputGroup.accepted();
        recordInputs(pair,gen,t,true);
      } else inputGroup.baseAccepted();
      gBridge.setSample(crec::SIG_RPM,v.rpm,t);
      gLastEngineReplyMs = t;
      gBleRetry.engineReply();
      gBridge.noteRpmMax(v.rpm);
      gBridge.setSample(crec::SIG_RAIL,v.railBar,t);
      const bool paired = gBridge.updateMotion(v.speed,v.fuelClph / 100.0,t);
      const int32_t estimate = highway && paired ? crec::highwayEstimate(v) : -1;
      gBridge.setMotionFuel((v.fuelClph+5)/10,estimate,t);
      gBridge.setOptional(crec::SIG_CLUTCH,v.clutch,t);
      if (highway && traceActive())
        Serial.printf("[FLOW] rpm=%ld spd=%ld inj=%ld clph=%ld estDlph=%ld\n",
                      (long)v.rpm,(long)v.speed,(long)v.injectionRaw,(long)v.fuelClph,(long)estimate);
      if (!paired && traceActive())
        Serial.printf("[SPEED] rejected %ld km/h at %lu\n",(long)v.speed,(unsigned long)t);
      publishBoost(v.mapDeciKpa*0.1f,t);
    } else if (inputs) {
      // The failed extension does not prove that clutch or injection failed.
      inputGroup.rejected();
      gInputsValid=false;
      gUseTempInputs=inputGroup.disabled();
      gMotionClock={};
      gLastWasMotion=false;
      if (traceActive()) Serial.printf("[INPUT] motion extension rejected reason=%s next=%s\n",
          !received ? "transport" : !parsed ? "response" : "disconnect",
          inputGroup.disabled() ? "temp" : "base");
    } else if (highway || clutch) {
      // Give the baseline group its normal error budget on the next tick.
      auto& extension = clutch ? gClutchGroup : gHighwayGroup;
      extension.rejected(millis());
      if (clutch) gBridge.setOptional(crec::SIG_CLUTCH,INT32_MIN,millis());
      gMotionClock={};
      gLastWasMotion=false;
      Serial.printf("[%s] group rejected, using base motion %s\n",
                    clutch ? "CLUTCH" : "FLOW",
                    extension.state == crec::OptionalGroup::Waiting ?
                    "for 5 s" : "until reconnect");
    } else if (++gMotionErrors>=2) {
      groupFallback("motion");
    }
    flushMmiFrames(gen);
    return true;
  }
  gLastWasMotion=false;
  if (temperatures) {
    gTemperatureClock.start(start,profile.temperatures);
    crec::TemperatureSample v;
    const bool inputs=logInputs() && gUseTempInputs && gInputTemp.available(start);
    const char* query=inputs ? "22202FF405F477F442F449F411" : crec::TEMP_QUERY;
    crec::DriverInputs pair{};
    if (exchangeCmd(query, reply, sizeof(reply), gen) &&
        crec::parseTemperatures(reply,v,inputs ? &pair : nullptr) && isBleGenLive(gen)) {
      gTempErrors=0;
      uint32_t t=millis();
      if (inputs) {
        gInputTemp.accepted();
        recordInputs(pair,gen,t,false);
      }
      gBridge.setSample(crec::SIG_OIL,v.oil,t);
      gBridge.noteOilMax(v.oil);
      gBridge.setSample(crec::SIG_COOL,v.coolant,t);
      gBridge.updateIntake(v.intake1,v.intake2,t);
      gBridge.setSample(crec::SIG_VOLT,v.centivolts,t);
    } else if (inputs) {
      gInputTemp.rejected(millis());
      gInputsValid=false;
      gTemperatureClock={};
      if (traceActive()) Serial.println("[INPUT] temperature extension rejected");
    } else if (++gTempErrors>=2) {
      groupFallback("temperature");
    }
  } else if (pollDue(POLL_BARO,start)) {
    float baro=0;
    if (exchangeCmd("0133",reply,sizeof(reply),gen) && crec::decodeMode01Baro(reply,baro)) {
      gBaroKpa=baro;
      gHasBaro=true;
      gBaroSeenMs=millis();
      schedulePoll(POLL_BARO,gBaroSeenMs,120000U);
    } else schedulePoll(POLL_BARO,millis(),5000U);
  } else if (knockDue) {
    pollKnock(gen,start,profile.knock,reply,sizeof(reply));
  } else if (lambdaDue) {
    pollSport(gen,start,0);
  } else if (extra) {
    pollSport(gen,start,extra);
  }
  flushMmiFrames(gen);
  return true;
}

// Single reads for profiles without a validated grouped engine layout.
// No CREC fallback, estimated fuel, sport probes or implicit extra ECUs.
static void pollIndividual(uint32_t gen, uint32_t nowMs) {
  const auto& engine=gVehicle->engine;
  const auto page=gPageLease.active(nowMs);
  const auto& profile=crec::PROFILES[page];
  if (gPage!=page) {
    gPage=page;
    if (traceActive()) Serial.printf("[PAGE] %u individual\n",unsigned(page));
  }
  const bool cdud=&engine==&crec::CDUD_ENGINE;
  const bool trace=cdud && traceActive();
  const int index=gIndividual.next(engine,nowMs,trace);
  // Only visit another controller immediately after fresh motion samples.
  if (slowDue(nowMs) && pollDue(POLL_AUX,nowMs) &&
      gBridge.ageMs(crec::SIG_SPD,nowMs)<650U && gBridge.ageMs(crec::SIG_RPM,nowMs)<650U) {
    pollSecondary(gen,nowMs+TICK_BUDGET_MS,&profile);
    schedulePoll(POLL_AUX,millis(),1200U);
  } else if (index>=0) {
    const auto& channel=engine.reads[index];
    char cmd[7]={}, reply[96];
    uint16_t bits=0;
    int32_t value=0;
    const bool decoded=crec::engineCommand(channel,cmd) &&
        exchangeCmd(cmd,reply,sizeof(reply),gen) && isBleGenLive(gen) &&
        crec::decodeEngineRead(channel,reply,value,&bits);
    const uint32_t t=millis();
    const bool valid=decoded && (!cdud || crec::cdudAccepts(channel,value,bits));
    const bool ok=valid && (channel.traceOnly() ||
                           crec::publishEngineRead(gBridge,channel.signal,value,t));
    // Only log the validated payload width. Never print raw adapter strings.
    if (trace) {
      if (decoded)
        Serial.printf("[CDUD] ms=%lu q=%s raw=%0*X value=%ld result=%s\\n",
                      (unsigned long)t,cmd,int(channel.bytes)*2,unsigned(bits),(long)value,
                      !ok ? "rejected" : channel.traceOnly() ? "trace" : "sent");
      else Serial.printf("[CDUD] ms=%lu q=%s result=unavailable\\n",(unsigned long)t,cmd);
    }
    gIndividual.finish(engine,index,t,ok);
    if (ok && (channel.signal==crec::SIG_RPM || channel.signal==crec::SIG_SPD)) {
      gLastEngineReplyMs=t;
      gBleRetry.engineReply();
    }
  }
  flushMmiFrames(gen);
}

// ---- Main polling cycle ----

static void pollCarTick() {
  bool ready = false;
  uint32_t gen = 0;
  getBleState(ready, gen);
  if (!ready) return;

  if (!transportReady(gen)) return;
  const uint32_t tickStartMs = millis();
  // An ELM prompt or AT OK proves only the BLE path. If all primary
  // engine reads fail (including repeated NO DATA), restart this session.
  // Optional unsupported PIDs alone never trigger recovery.
  if (tickStartMs - gLastEngineReplyMs >= 15000U) {
    forceBleReconnect("no valid engine response for 15s");
    return;
  }
  const uint32_t deadlineMs = tickStartMs + TICK_BUDGET_MS;
  uint32_t nowMs = tickStartMs;
  char reply[256] = {0};

  if (gNeedObdReset) {
    if (!restoreObdHeader(true, gen, deadlineMs)) {
      // The first recovery turn can itself time out. Retry the full
      // engine header once, only if the expired prompt actually arrives.
      if (gDrain.pending && !gHeaderRetry) {
        gHeaderRetry=true;
        return;
      }
      if (isBleGenLive(gen)) forceBleReconnect("OBD header restore failed");
      return;
    }
    gHeaderRetry=false;
    gNeedObdReset = false;
    flushMmiFrames(gen);
    return;
  }

  if (gVehicle->engine.reader==crec::Reader::Individual) {
    pollIndividual(gen,tickStartMs);
    return;
  }
  if (groupTick(gen)) return;
  // Leave the single-query fallback budget for essential signals. Any
  // previous lambda value expires on both ends without being refreshed.
  // Each slow ECU gets a separate tick. Refresh motion first and transmit
  // immediately so the following address changes cannot delay its delivery.
  const bool slow = gSlowPending;
  gSlowPending = false;
  if (canContinueTick(gen, deadlineMs, 0U) && pollDue(POLL_RPM, millis())) {
    int32_t rpm = 0;
    if (exchangeBounded("010C", reply, sizeof(reply), gen, deadlineMs, 0U) &&
        crec::decodeMode01Rpm(reply, rpm)) {
      uint32_t t = millis();
      gBridge.setSample(crec::SIG_RPM, rpm, t);
      gLastEngineReplyMs = t;
      gBleRetry.engineReply();
      gBridge.noteRpmMax(rpm);
      schedulePoll(POLL_RPM, t, 300U);
    } else {
      schedulePoll(POLL_RPM, millis(), 200U);
    }
  }

  if (canContinueTick(gen, deadlineMs, 0U) && pollDue(POLL_SPD, millis())) {
    int32_t spd = 0;
    if (exchangeBounded("010D", reply, sizeof(reply), gen, deadlineMs, 0U) &&
        crec::decodeMode01Speed(reply, spd)) {
      uint32_t t = millis();
      gLastEngineReplyMs = t;
      gBleRetry.engineReply();
      if (!gBridge.updateSpeed(spd, t) && traceActive())
        Serial.printf("[SPEED] rejected %ld km/h at %lu\n",(long)spd,(unsigned long)t);
      schedulePoll(POLL_SPD, t, 500U);
    } else {
      schedulePoll(POLL_SPD, millis(), 200U);
    }
  }

  // Keep the speed and fuel endpoints close even when other ECUs are slow.
  if (pollDue(POLL_FUEL, millis()) && canContinueTick(gen, deadlineMs)) {
    int32_t clph = 0;
    if (exchangeBounded("22204C", reply, sizeof(reply), gen, deadlineMs) &&
        crec::decodeFuelClph(reply, clph)) {
      uint32_t t = millis();
      gBridge.setSample(crec::SIG_FUEL, (clph + 5) / 10, t);
      gBridge.updateFuelRate(clph / 100.0, t);
      schedulePoll(POLL_FUEL, t, 1000U);
    } else {
      schedulePoll(POLL_FUEL, millis(), 2000U);
    }
  }

  flushMmiFrames(gen);
  if (!canContinueTick(gen, deadlineMs)) return;

  // Reserve the secondary turn for one controller and its header restore.
  if (!slow && pollDue(POLL_BOOST, millis()) && canContinueTick(gen, deadlineMs)) {
    float mapKpa = 0.0f;
    if (exchangeBounded("22202A", reply, sizeof(reply), gen, deadlineMs) &&
        crec::decodeUdsMapKpa(reply, mapKpa)) {
      uint32_t t = millis();
      schedulePoll(POLL_BOOST, t, 350U);
      publishBoost(mapKpa,t);
    } else {
      schedulePoll(POLL_BOOST, millis(), 1200U);
    }
  }
  if (!slow) {
    // Never run slow ticks back-to-back. Time spent on a slow block must
    // not cause it to monopolize the next engine pass.
    nowMs = millis();
    // 1. Fast Mode 01 PIDs (Simos 16)
    if (canContinueTick(gen, deadlineMs, 0U) && pollDue(POLL_BARO, nowMs)) {
      float baro = 0.0f;
      if (exchangeBounded("0133", reply, sizeof(reply), gen, deadlineMs, 0U) &&
          crec::decodeMode01Baro(reply, baro)) {
        gBaroKpa = baro;
        gBaroSeenMs = millis();
        gHasBaro = true;
        schedulePoll(POLL_BARO, gBaroSeenMs, 120000U);
      } else {
        schedulePoll(POLL_BARO, millis(), 5000U);
      }
    }

    if (canContinueTick(gen, deadlineMs, 0U) && pollDue(POLL_COOL, nowMs)) {
      int32_t cool = 0;
      if (exchangeBounded("0105", reply, sizeof(reply), gen, deadlineMs, 0U) &&
          crec::decodeMode01Coolant(reply, cool)) {
        uint32_t t = millis();
        gBridge.setSample(crec::SIG_COOL, cool, t);
        schedulePoll(POLL_COOL, t, 4500U);
      } else {
        schedulePoll(POLL_COOL, millis(), 2500U);
      }
    }

    if (canContinueTick(gen, deadlineMs, 0U) && pollDue(POLL_VOLT, nowMs)) {
      int32_t cv = 0;
      if (exchangeBounded("0142", reply, sizeof(reply), gen, deadlineMs, 0U) &&
          crec::decodeMode01VoltageCentiV(reply, cv)) {
        uint32_t t = millis();
        gBridge.setSample(crec::SIG_VOLT, cv, t);
        schedulePoll(POLL_VOLT, t, 7000U);
      } else {
        schedulePoll(POLL_VOLT, millis(), 3000U);
      }
    }

    if (canContinueTick(gen, deadlineMs, 0U) && pollDue(POLL_RAIL, nowMs)) {
      int32_t rail = 0;
      if (exchangeBounded("0123", reply, sizeof(reply), gen, deadlineMs, 0U) &&
          crec::decodeMode01FuelRailBar(reply, rail)) {
        uint32_t t = millis();
        gBridge.setSample(crec::SIG_RAIL, rail, t);
        schedulePoll(POLL_RAIL, t, 1200U);
      } else {
        schedulePoll(POLL_RAIL, millis(), 2000U);
      }
    }

    // Ship fresh Mode 01 values immediately if any arrived before entering UDS
    flushMmiFrames(gen);
    if (!canContinueTick(gen, deadlineMs)) return;

    // 2. 01_ECU UDS (7E0/7E8)
    nowMs = millis();
    bool doIat = pollDue(POLL_IAT, nowMs);
    bool doOil = pollDue(POLL_OIL, nowMs);
    bool doKnock = pollDue(POLL_KNOCK, nowMs);

    if (doIat && canContinueTick(gen, deadlineMs)) {
      int32_t b1 = 0, b2 = 0;
      if (exchangeBounded("22F477", reply, sizeof(reply), gen, deadlineMs) &&
          crec::decodeUdsIatBanks(reply, b1, b2)) {
        uint32_t t = millis();
        gBridge.updateIntake(b1,b2,t);
        schedulePoll(POLL_IAT, t, 1500U);
      } else {
        gBridge.updateIntake(INT32_MIN,INT32_MIN,millis());
        schedulePoll(POLL_IAT, millis(), 2500U);
      }
    }
    if (doOil && canContinueTick(gen, deadlineMs)) {
      float oilC = 0.0f;
      if (exchangeBounded("22202F", reply, sizeof(reply), gen, deadlineMs) &&
          crec::decodeUdsOilTempC(reply, oilC)) {
        uint32_t t = millis();
        int32_t oilFloor = static_cast<int32_t>(std::floor(oilC));
        gBridge.setSample(crec::SIG_OIL, oilFloor, t);
        gBridge.noteOilMax(oilFloor);
        schedulePoll(POLL_OIL, t, 4500U);
      } else {
        schedulePoll(POLL_OIL, millis(), 3000U);
      }
    }
    if (doKnock && canContinueTick(gen, deadlineMs)) {
      if (exchangeBounded(crec::KNOCK_QUERY, reply, sizeof(reply), gen, deadlineMs) &&
          isBleGenLive(gen) && gBridge.updateKnock(reply, millis())) {
        schedulePoll(POLL_KNOCK, millis(), 1200U);
      } else {
        schedulePoll(POLL_KNOCK, millis(), 2500U);
      }
    }

    flushMmiFrames(gen);
    nowMs = millis();
    gSlowPending = slowDue(nowMs);
    return;
  }

  flushMmiFrames(gen);
  if (!canContinueTick(gen, deadlineMs)) return;
  pollSecondary(gen,deadlineMs,nullptr);
}

void setup() {
  pinMode(PIN_LED, OUTPUT);
  setLed(true);
  pinMode(PIN_BOOT, INPUT_PULLUP);

  Serial.begin(115200);
  delay(250);
  Serial.println("\n=== Audi CREC -> MIBDash (ESP32-C3) ===");

  int64_t wireSid = crec::WIRE_SID_BASE;
  int32_t tripId = crec::TRIP_ID_BASE;
  loadConfigAndCounters(wireSid, tripId);
  gBridge.begin(wireSid, tripId, FW_VERSION, gDeviceId);

  gRxSem = xSemaphoreCreateBinary();
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    Serial.printf("[WIFI] STA disconnected reason=%u\n",
                  unsigned(info.wifi_sta_disconnected.reason));
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  BLEDevice::init("AudiCREC-ESP32");
  BLEDevice::setPower(ESP_PWR_LVL_P6);
#if defined(CONFIG_NIMBLE_ENABLED)
  BLEDevice::setMTU(128);  // NimBLE starts MTU exchange during connect().
  esp_timer_create_args_t timerArgs = {};
  timerArgs.callback = cancelPendingConnect;
  timerArgs.name = "vlink-connect";
  if (esp_timer_create(&timerArgs, &gConnectTimer) != ESP_OK)
    Serial.println("[BLE] Connect timer unavailable; using library timeout");
#endif

  if (gCfg.wifiSsid.isEmpty()) {
    startConfigPortal(false);
    return;
  }

#ifndef CREC_DISABLE_HISTORY
  gLogQueue = xQueueCreate(1, sizeof(HistoryUpdate));
  if (!gLogQueue || xTaskCreate(historyTask, "esp-log", 4096, nullptr, 1, nullptr) != pdPASS) {
    if (gLogQueue) vQueueDelete(gLogQueue);
    gLogQueue = nullptr;
    Serial.println("[LOG] History unavailable, continuing telemetry");
  }
#endif

  Serial.printf("[INIT] SSID='%s' target=%s:%u sid=%lld tripId=%ld (hold BOOT 3s anytime for portal)\n",
                gCfg.wifiSsid.c_str(), gCfg.udpHost.c_str(),
                static_cast<unsigned>(gActiveUdpPort), static_cast<long long>(wireSid),
                static_cast<long>(tripId));
}

void loop() {
  uint32_t nowMs = millis();
  updateStatusLed(nowMs);
  bool wasPortal = gPortalMode;
  serviceSerialCli();
  serviceBootButton(nowMs);

  if (gPortalMode) {
    if (!wasPortal) return;  // Freshly entered portal; avoid same-iteration check
    gWebServer.handleClient();
    // Auto-exit setup portal after 5 minutes when credentials already exist (underflow-safe)
    if (!gCfg.wifiSsid.isEmpty() &&
        crec::isElapsedAtLeast(millis(), gPortalStartedMs, PORTAL_TIMEOUT_MS)) {
      Serial.println("[PORTAL] Timeout reached -> rebooting to normal mode");
      delay(200);
      ESP.restart();
    }
    delay(10);
    return;
  }

  serviceWifi(nowMs);
#ifndef CREC_DISABLE_HISTORY
  recordHistory(millis());
#endif
  static uint32_t lastStatus = 0;
  if (nowMs - lastStatus >= 5000U) {
    lastStatus = nowMs;
    printBridgeStatus();
  }
  // Do not start a blocking scan or another poll while BOOT is held.
  if (gBootBtnPressedMs != 0) {
    delay(10);
    return;
  }

  // Immediately close the MIBDash session twice on BLE disconnect
  if (takeDisconnectNotify()) {
    char discPkt[96];
    size_t n = gBridge.formatDisconnectPacket(discPkt, sizeof(discPkt));
    if (n > 0) {
      sendToMmi(discPkt, n, nowMs);
      delay(25);
      sendToMmi(discPkt, n, nowMs);
      Serial.printf("[UDP] Sent disconnect: %s\n", discPkt);
    }
  }

  bool bleReady = false;
  uint32_t unusedGen = 0;
  getBleState(bleReady, unusedGen);
  if (!bleReady) {
    // Give the MMI association a head start before running an active BLE scan.
    if (!gWifiWasConnected && nowMs - gLastWifiAttemptMs < 2000U) {
      delay(20);
      return;
    }
    if (gBleRetry.begin(nowMs,gWifiWasConnected)) {
      if (traceActive()) Serial.printf("[LINK] scan interval_ms=%lu free=%lu\n",
          (unsigned long)gBleRetry.interval(gWifiWasConnected),(unsigned long)ESP.getFreeHeap());
      connectVLinker();
    }
    delay(40);
    return;
  }

  pollCarTick();
  delay(gFallback ? 25 : 5);
}
