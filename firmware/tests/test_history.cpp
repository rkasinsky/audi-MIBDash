#include "crec_log_server.h"

#include <algorithm>
#include <cassert>
#include <string>
#include <poll.h>

using namespace crec;

static std::string render(const History& history, History::Reader reader) {
  char line[History::LineBytes];
  std::string out;
  while (!reader.finished) {
    size_t n = history.line(reader, line, sizeof(line));
    assert(n && n < sizeof(line) && line[0]=='[' && line[n-1]=='\n');
    out.append(line,n);
  }
  assert(!history.line(reader,line,sizeof(line)));
  return out;
}

static void testSamples() {
  MibBridge b;
  b.begin(123,456,"private-version","private-source");
  b.setSample(SIG_SPD,0,3500);
  b.setSample(SIG_GBX,111,2000);
  b.setSample(SIG_TCU_TEMP,91,2300);
  b.setSample(SIG_BSTC,-80,3499);
  b.setSample(SIG_KNK,-38,0);
  b.setSample(SIG_IAT,63,3500);
  History h;
  DriveObservation drive;
  assert(drive.capture("62210E06","62103502","62103B00",1,3600,3850));
  auto first = logSample(b,4001,3,true,true,true);
  first.drive=drive.take(4001,1,true);
  assert(first.drive==0x1620 && !drive.take(4002,1,true));
  first.inputs={38,32};
  first.inputAgePlusOne=51;
  h.append(first);
  assert(drive.capture("62210E00","62103500","62103B00",1,0,600));
  assert(drive.take(1000,1,true)==0x1000);
  assert(drive.capture("62210E06","62103501","62103B01",2,UINT32_MAX-100,200));
  assert(drive.take(500,2,true)==0x1611);
  for (int why=0;why<3;why++) {
    assert(drive.capture("62210E06","62103501","62103B02",2,100,500));
    assert(!drive.take(why==0 ? 2601 : 800,why==1 ? 3 : 2,why!=2));
  }
  assert(!drive.capture("62210E06","62103500","62103B02",3,0,1001));
  assert(!drive.capture("62210E06","62103B00","62103502",3,0,400));
  assert(!drive.capture("62210E06","62103500","7F2231",3,0,400));
  assert(!drive.capture("62210E05","62103500","62103B00",3,0,400));
  assert(!drive.capture("62210E06","621035FF","62103B00",3,0,400));
  assert(b.seq()==0);
  char cmd[512];
  assert(b.buildCmd1(4001,cmd,sizeof(cmd)));
  assert(std::strstr(cmd,"gbx=111@2001") && std::strstr(cmd,"spd=0@501"));
  b.invalidateTcuTemp();
  h.append(logSample(b,5001,3,true,false,true));
  h.append(logSample(b,6001,0,false,true,true));
  const std::string text=render(h,h.snapshot(6001));
  assert(text.find("[CREC4] rows=3 ")==0);
  assert(text.find("private")==std::string::npos);
  assert(text.find("[4001,3,7] 0@501,-,111@2001,91@1701,-,-,-,-,-80@502,-,620,2620@50\n")!=std::string::npos);
  assert(text.find("[5001,3,1] 0@1501,-,111@3001,-,-,-,-,-,-80@1502,-,-,-\n")!=std::string::npos);
  assert(text.find("[6001,0,6] -,-,-,-,-,-,-,-,-,-,-,-\n[END] rows=3\n")!=std::string::npos);
  assert(h.snapshot(4001+LOG_WINDOW_MS).total==2);
  assert(h.snapshot(6001+LOG_WINDOW_MS).total==0);
  b.setSample(SIG_RPM,40000,42);
  b.setSample(SIG_GBX,-10,UINT32_MAX-57);
  auto s=logSample(b,42,0,true,true,false);
  assert(s.ages[1]==UINT16_MAX && s.ages[2]==100 && s.values[2]==-10);
}

static void testWrapAndSize() {
  LogClock clock;
  assert(clock.due(UINT32_MAX-400));
  assert(!clock.due(598) && clock.due(599));
  assert(clock.due(4900) && !clock.due(4900) && clock.due(5599));

  History h;
  assert(render(h,h.snapshot(0)).find("[END] rows=0\n")!=std::string::npos);
  LogSample s{};
  for (size_t j=0;j<LOG_COLUMNS;++j) {
    s.values[j]=INT16_MIN;
    s.ages[j]=SIGNAL_SPECS[LOG_FIELDS[j]].stale_ms;
  }
  s.drive=0x1622;
  s.page=5;
  s.flags=7;
  s.inputs={0,255};
  s.inputAgePlusOne=3001;
  for(unsigned i=0;i<1000;++i) {
    s.ms=UINT32_MAX-(999-i)*1000;
    h.append(s);
  }
  auto r=h.snapshot(UINT32_MAX);
  assert(r.total==420);
  auto baseline=render(h,r);
  assert(baseline.size()<=65536 && baseline.find("622,00FF@3000\n")!=std::string::npos);
  assert(std::count(baseline.begin(),baseline.end(),'\n')==422);
  assert(baseline.find("[4294548295,5,7]")!=std::string::npos);
  for(unsigned i=0;i<4;i++) {
    s.ms=999+i*1000;
    h.append(s);
  }
  // An in-flight export isn't altered when the next samples arrive.
  assert(render(h,r)==baseline);
  assert(render(h,h.snapshot(s.ms))!=baseline);
  assert(h.snapshot(s.ms+LOG_WINDOW_MS).total==0);
}

static int connectLocal() {
  int fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
  assert(fd>=0);
  sockaddr_in a{};
  a.sin_family=AF_INET;
  a.sin_port=htons(ESP_LOG_PORT);
  a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  if (connect(fd,reinterpret_cast<sockaddr*>(&a),sizeof(a))<0) {
    close(fd);
    return -1;
  }
  timeval timeout{1,0};
  assert(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))==0);
  return fd;
}

// connect() can return before a nonblocking accept succeeds on loopback.
// Pump the server until the peer observes data (or EOF for a rejected peer).
static void waitForPeer(LogServer& server, History& history, const LogAccess& access,
                        uint32_t now, int fd) {
  pollfd peer{fd, POLLIN, 0};
  for (unsigned i=0;i<500;i++) {
    server.poll(history,access,now);
    const int ready=::poll(&peer,1,2);
    if (ready>0) {
      assert(peer.revents & (POLLIN|POLLHUP));
      return;
    }
    assert(ready==0 || errno==EINTR);
  }
  assert(false && "no loopback response");
}

static std::string receive(int fd) {
  std::string out;
  char buf[2048];
  for (;;) {
    auto n=recv(fd,buf,sizeof(buf),0);
    if (!n) break;
    if (n<0 && errno==EINTR) continue;
    assert(n>0);
    out.append(buf,n);
  }
  close(fd);
  return out;
}

static void testServer() {
  uint32_t local=htonl(INADDR_LOOPBACK), other=htonl(0x7f000002U);
  assert(!LogAccess::station(local,other,local,0).allowed(1));
  assert(!LogAccess::station(local,local,local,0).allowed(1));
  assert(LogAccess::station(local,other,other,UINT32_MAX-50).allowed(50));
  LogServer server;
  History h;
  LogSample s{};
  for(unsigned i=0;i<420;i++) {
    s.ms=i*1000;
    h.append(s);
  }
  const uint32_t now=s.ms;
  LogAccess denied{local,other,now};
  server.poll(h,denied,now);
  int fd=connectLocal();
  assert(fd>=0);
  waitForPeer(server,h,denied,now,fd);
  assert(receive(fd).empty());
  // Use loopback for both endpoints in this host-only test.
  LogAccess ok{local,local,now};
  server.poll(h,ok,now);
  fd=connectLocal();
  assert(fd>=0);
  auto expected=render(h,h.snapshot(now));
  std::string data;
  for (unsigned i=0;i<200;i++) {
    waitForPeer(server,h,ok,now,fd);
    char buf[2048];
    const auto n=recv(fd,buf,sizeof(buf),0);
    if (n<0 && errno==EINTR) continue;
    assert(n>=0);
    if (!n) break;
    data.append(buf,n);
  }
  assert(data==expected);
  close(fd);
  fd=connectLocal();
  assert(fd>=0);
  waitForPeer(server,h,ok,now+200,fd);
  server.poll(h,ok,now+200+LOG_SEND_MS);
  auto partial=receive(fd);
  assert(!partial.empty() && partial.find("[END]")==std::string::npos);
  server.poll(h,ok,now+MMI_REPLY_TTL_MS);
  assert(connectLocal()<0);
  ok.confirmedAt=now+MMI_REPLY_TTL_MS;
  server.poll(h,ok,ok.confirmedAt);
  fd=connectLocal();
  assert(fd>=0);
  waitForPeer(server,h,ok,ok.confirmedAt,fd);
  server.poll(h,{},ok.confirmedAt+10);
  assert(receive(fd).find("[END]")==std::string::npos);
  assert(connectLocal()<0);
}

static void testDriveGroup() {
  DriveObservation d;
  assert(d.captureGroup("00A\r0:62210E061035\r1:01103B01AAAAAA",2,55,210));
  assert(d.take(211,2,true)==0x1611 && !d.take(212,2,true));
  assert(d.captureGroup("62210E00103500103B00",9,UINT32_MAX-150,100));
  assert(d.take(101,9,true)==0x1000);
  assert(d.captureGroup("62210E06103502103B00",9,0,100));
  assert(!d.take(150,8,true));
  assert(!d.captureGroup("62210E06103502103B00",9,0,1001));
  for(const char* bad: {"62210E06103500","62210E06103B00103501","62210E03103501103B00",
        "62210E08103500103B00","62210E061035FF103B00","62210E00103500103B03",
        "62210E06103500103B0000","NO DATA","7F2231"}) {
    assert(d.captureGroup("62210E06103500103B00",9,0,100));
    assert(!d.captureGroup(bad,9,200,300) && !d.take(305,9,true));
  }
}

int main() {
  testDriveGroup();
  testSamples();
  testWrapAndSize();
  testServer();
  std::printf("History OK: TTL, gaps, wrap, bounds, loopback, peer, timeout and disconnect (%zu bytes)\n",sizeof(History));
}
