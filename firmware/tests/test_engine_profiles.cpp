#include "crec_fast.h"
#include <initializer_list>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace crec;

struct Settings {
  std::string id;
  bool present=false, writable=true;
  bool isKey(const char* key) { assert(!std::strcmp(key,"vehicle")); return present; }
  std::string getString(const char* key,const char* fallback) {
    return isKey(key) ? id : fallback;
  }
  size_t putString(const char* key,const char* value) {
    assert(!std::strcmp(key,"vehicle"));
    if (!writable) return 0;
    present=true;
    id=value;
    return id.size();
  }
};

static void testSelection() {
  Settings prefs;
  assert(&loadVehicle(prefs)==vehicleById("crec") && !prefs.present);
  assert(saveVehicle(prefs,*vehicleById("obd4g")));
  assert(&loadVehicle(prefs)==vehicleById("obd4g"));
  prefs.writable=false;
  assert(!saveVehicle(prefs,*vehicleById("crec")));
  assert(&loadVehicle(prefs)==vehicleById("obd4g"));
  prefs.id="removed";
  assert(&loadVehicle(prefs)==vehicleById("obd"));
  assert(storedVehicle(nullptr).engine.reader==Reader::Simos16);
  assert(storedVehicle("crec").engine.reader==Reader::Simos16);
  for (const auto& p : VEHICLES) {
    assert(vehicleById(p.id)==&p && &storedVehicle(p.id)==&p);
    assert(p.engine.reads[0].signal==SIG_RPM && p.engine.count<=MAX_READS);
    for (size_t i=0;i<p.engine.count;++i) assert(validRead(p.engine.reads[i]));
  }
  for (const char* id : {"","CREC","removed","obd4g ","22 F423"}) {
    assert(!vehicleById(id));
    const auto& p=storedVehicle(id);
    assert(p.engine.reader==Reader::Individual);
    assert(!p.dl501 && !p.sportDiff && !p.airSuspension);
  }
  const auto& p=storedVehicle("obd4g");
  assert(&p.engine==&storedVehicle("obd").engine && p.dl501 && p.sportDiff && p.airSuspension);
}

static void testScalarMap() {
  struct Sample { const char* request; const char* response; int32_t value; };
  const Sample samples[]={
    {"010C","41 0C 0C 80",800}, {"010D","410D00",0}, {"015E","415E001F",155},
    {"0105","41057A",82}, {"015C","415C23",-5}, {"0142","414238A4",1450},
  };
  static_assert(sizeof(samples)/sizeof(samples[0])==BASIC_ENGINE.count);
  for (size_t i=0;i<BASIC_ENGINE.count;i++) {
    const auto& r=BASIC_READS[i];
    char cmd[7]; int32_t v=-1;
    assert(engineCommand(r,cmd) && !std::strcmp(cmd,samples[i].request));
    assert(decodeEngineRead(r,samples[i].response,v) && v==samples[i].value);
    for (const char* bad : {"NO DATA","7F0112","410D","41","410D0100","410D11\r410D22"})
      assert(!decodeEngineRead(r,bad,v) && v==samples[i].value);
  }
  // An isolated test profile verifies independent addressing and scaling.
  constexpr EngineRead synthetic[]={
    {SIG_RPM,Service::Uds,0x1234,600,2,1,0,4},
    {SIG_SPD,Service::Uds,0x1235,500,2,1,0,10},
    {SIG_OIL,Service::Uds,0x1236,4000,2,1,-2731,10},
  };
  static_assert(validReads(synthetic));
  constexpr EngineRead duplicate[]={synthetic[0],synthetic[1],synthetic[1]};
  static_assert(!validReads(duplicate));
  constexpr EngineRead swapped[]={synthetic[1],synthetic[0]};
  static_assert(!validReads(swapped));
  char cmd[7]; int32_t v;
  assert(engineCommand(synthetic[0],cmd) && !std::strcmp(cmd,"221234"));
  assert(decodeEngineRead(synthetic[0],"6212340C80",v) && v==800);
  assert(decodeEngineRead(synthetic[1],"621235014A",v) && v==33);
  assert(decodeEngineRead(synthetic[2],"6212360E2F",v) && v==90);
  assert(!decodeEngineRead(synthetic[2],"6212350E2F",v));
  assert(!decodeEngineRead(synthetic[2],"6212360E",v));
  auto bad=synthetic[0];
  bad.service=Service::Obd;
  assert(!engineCommand(bad,cmd));
  bad.service=static_cast<Service>(0x2E);
  assert(!engineCommand(bad,cmd));
  bad=synthetic[0];bad.signal=SIG_RAIL;
  assert(!engineCommand(bad,cmd));
  bad=synthetic[0];bad.divisor=0;
  assert(!decodeEngineRead(bad,"6212340C80",v));
  HeaderRestore restore;
  const char* headers[]={"ATFCSM 0","ATSH 701","ATCRA 709"};
  size_t i=0;
  assert(restore.run(true,7,3000,[]{return 0U;},[&](const char* c,uint32_t){
    return i<3 && std::strcmp(c,headers[i++])==0;
  },{"ATSH 701","ATCRA 709"}) && i==3);
}

static void testPolling() {
  IndividualPoll poll;
  const uint32_t t=UINT32_MAX-200U;
  assert(poll.next(CREC_ENGINE,t)==-1);
  assert(poll.next(BASIC_ENGINE,t)==1);
  poll.finish(BASIC_ENGINE,1,t,true);
  poll.finish(BASIC_ENGINE,0,t,true);
  poll.finish(BASIC_ENGINE,2,t,false);
  assert(!poll.due(1,t+499) && poll.due(1,t+500));
  assert(!poll.due(2,t+29999) && poll.due(2,t+30000));
  poll={};
  assert(poll.due(2,0));
  MibBridge b;
  b.begin(11,12,"test","fixture");
  assert(!publishEngineRead(b,SIG_RAIL,999,1));
  assert(!publishEngineRead(b,SIG_SPD,255,1));
  for (unsigned ms : {1000U,2000U,3000U}) {
    assert(publishEngineRead(b,SIG_SPD,36,ms));
    assert(publishEngineRead(b,SIG_FUEL,155,ms+30));
  }
  char out[512];
  assert(b.buildCmd1(3100,out,sizeof(out),true));
  assert(std::strstr(out," fuel=16") && !std::strstr(out," rail="));
  assert(b.buildTrip1(out,sizeof(out)) && std::strstr(out," dist=20 time=2 fuel=1"));
  b.startNewSession();
  int32_t v; uint32_t age;
  assert(!b.readSample(SIG_FUEL,3400,v,age));
}

static void testCdud() {
  const auto& engine=vehicleById("cdud")->engine;
  assert(engine.count==11 && !vehicleById("cdud")->dl501);
  assert(&vehicleById("cdud4g")->engine==&engine && vehicleById("cdud4g")->dl501);
  int32_t v=0; uint16_t raw=0;
  const auto& fuel=engine.reads[2];
  assert(decodeEngineRead(fuel,"62 11 1A 00 64",v,&raw) && v==100 && raw==100);
  assert(cdudAccepts(fuel,v,raw));
  assert(decodeEngineRead(fuel,"62111A0000",v,&raw) && v==0 && cdudAccepts(fuel,v,raw));
  assert(decodeEngineRead(fuel,"62111AFF9C",v,&raw) && v==-100 && !cdudAccepts(fuel,v,raw));
  assert(!decodeEngineRead(fuel,"62111B0064",v));
  assert(!decodeEngineRead(fuel,"62111A00",v));
  const auto& oil=engine.reads[4];
  assert(decodeEngineRead(oil,"6211BE0E2F",v,&raw) && v==90 && cdudAccepts(oil,v,raw));
  assert(decodeEngineRead(oil,"6211BE0A47",v,&raw) && v==-10 && cdudAccepts(oil,v,raw));
  assert(decodeEngineRead(oil,"6211BE7FFF",v,&raw) && !cdudAccepts(oil,v,raw));
  assert(decodeEngineRead(engine.reads[6],"410F55",v) && v==45);
  assert(decodeEngineRead(engine.reads[7],"6211690BB8",v) && v==3000);
  for (size_t i=0;i<engine.count;++i) assert(engine.reads[i].traceOnly()==(i>=7));
}

int main() {
  testCdud();
  testSelection();
  testScalarMap();
  testPolling();
  std::puts("Engine profiles: selection, validation, units, timing and integration OK");
}
