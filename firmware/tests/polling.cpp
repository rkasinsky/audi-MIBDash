// Compiled with the polling section of the sketch. No serial, network or car.
#include "crec_fast.h"
#include <cstring>
#include "crec_history.h"
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using std::string;
static uint32_t clockMs=UINT32_MAX-300000, generation=1;
static bool connected=true, gNeedObdReset=false;
static int gTransportErrors=0;
static unsigned reconnects=0, polls=0, late=0, restores=0, maxTick=0, drops=0;
static unsigned forced=0, rejected=0, driveReports=0, largest=0;
static crec::MibBridge gBridge;
#ifndef CREC_DISABLE_HISTORY
static bool gLogQueue=true;
static crec::DriveObservation gDriveLog;
#endif
struct SerialMock {
    void println(const char*) {}
    void printf(const char*,...) {}
} Serial;
static void printBellows() {}
static bool tracing=false;
static bool traceActive() { return tracing; }
static uint32_t millis() { return clockMs; }
static bool isBleGenLive(uint32_t gen) { return connected && gen==generation; }
static void getBleState(bool& ready,uint32_t& gen) {ready=connected;gen=generation;}
static void forceBleReconnect(const char*) { connected=false; ++forced; }
static string scenario="normal", tx="7E0", rx="7E8";
static bool flowControl=false;
static std::map<string,std::vector<unsigned>> samples;
static std::map<string,unsigned> counts;
static std::mt19937 rng(26);
static std::map<string,uint32_t> failedAt;
static unsigned groupedMs=245;
static const uint32_t baseMs=clockMs;
static unsigned pageIndex=0;
static std::ofstream wire;
static bool exchangeCmd(const char*,char*,size_t,uint32_t,uint32_t=1200U);
static void sendToMmi(const char*,size_t,uint32_t);
static bool takeLatePrompt();
#include "sched.inc"
static bool injected=false;
static unsigned slowHeaders=0;
static uint32_t delayedMs=0;
static unsigned restoreStep=0;
static bool takeLatePrompt() {
    assert(gDrain.pending);
    return delayedMs && millis()-gDrain.since>=delayedMs;
}

static int expectedRx(const string& cmd) {
    if(cmd=="222104" || cmd=="220301" || cmd=="22210E" || cmd=="221035" || cmd=="22103B"
        || cmd=="22210E1035103B") return 1;
    if(cmd.rfind("222B03",0)==0 || cmd=="222B04") return 2;
    return cmd.rfind("222B",0)==0 ? 3 : 0;
}
static string answer(const string& c) {
    if (c==crec::FAST_QUERY || c==crec::HIGHWAY_QUERY || c==crec::CLUTCH_QUERY) {
        if (c!=crec::FAST_QUERY && (scenario=="recover" || scenario=="repeated")) {
            if (counts[c]==4) {
                failedAt[c]=millis();
                return "NO DATA";
            }
            if (counts[c]==5) {
                assert(millis()-failedAt.at(c)>=5000U && millis()-failedAt.at(c)<10000U);
                if (scenario=="repeated") return "7F2231";
            }
        }
        if (scenario=="fallback" || (scenario=="reject" && c!=crec::FAST_QUERY)) return "7F2231";
        string v="62F40C2000202A0384F4230384F40D64204C0320";
        return v+(c==crec::FAST_QUERY?"":c==crec::HIGHWAY_QUERY?"20970012":"46E301");
    }
    if (c==crec::TEMP_QUERY) return "62202F0E4DF40582F4770547004800F44236B0";
    if (c=="22210E1035103B" || c=="222B032B04") {
        if (scenario=="reject") return "7F2231";
        if (scenario=="partial") return c=="222B032B04"?"622B0341":"62210E06103500";
        return c=="222B032B04"?"622B03412B0442":"62210E06103500103B00";
    }
    if (c=="0133") return "413364";
    if (c=="010C") return "410C2000";
    if (c=="010D") return "410D64";
    if (c=="0105") return "410582";
    if (c=="010F") return "410F55";
    if (c=="010B") return "410BA0";
    if (c=="221169") return "6211690BB8";
    if (c=="22113D") return "62113D04B0";
    if (c=="2211BE") return scenario=="cdudPartial" ? "NO DATA" : "6211BE0E2F";
    if (c=="22111A") return scenario=="cdudPartial" ? "62111AFF9C" : "62111A0320";
    if (c=="015C") return scenario=="obdPartial" ? "NO DATA" : "415C86";
    if (c=="015E") return scenario=="obdPartial" ? "7F0112" : "415E00A0";
    if (c=="0123") return "41230384";
    if (c=="0142") return "414236B0";
    if (c=="0113") return "411333";
    if (c=="011D") return "411100";
    if (c=="0138") return "41386E148000";
    if (c=="0144") return "41446CCD";
    if (c=="0170") return "NO DATA";
    if (c.rfind("22F434",0)==0) {
        string v="62F43480008000";
        for(size_t i=6;i<c.size();i+=4) {
            string pid=c.substr(i,4);
            if(pid=="F438")v+="F4386E148000";
            else if(pid=="F444")v+="F4446CCD";
            else return "NO DATA";
        }
        return v;
    }
    if (c.rfind("0134",0)==0) {
        string v="413480008000";
        for(size_t i=4;i<c.size();i+=2) {
            string pid=c.substr(i,2);
            if(pid=="38")v+="386E148000";
            else if(pid=="44")v+="446CCD";
            else return "NO DATA";
        }
        return v;
    }
    if (c=="22200A200B200C200D200E200F")return "62200A0000200B0026200CFEAE200DFFB5200E0000200F0071";
    if (c=="222B03") return "622B0341";
    if (c=="222B04") return "622B0442";
    if (c=="222BAE") return "622BAE9C";
    if (c=="222B84") return "622B8440";
    if (c==crec::AIR_QUERY) {
        if (scenario=="reject" || (scenario=="recover" && counts[c]==4) ||
            (scenario=="repeated" && counts[c]>=4)) return "NO DATA";
        return "622BAE9C2B84402B94022B8EB92B90BB";
    }
    if (c==crec::BELLOWS_QUERY) return "622BB0452BB1452BB23E2BB33E";
    if (c==crec::AIR_FLAGS_QUERY) {
        assert(gTraceAir && traceActive() && gAirFlagsSupported);
        return scenario=="airReject" ? "7F2231" : "622B89012BAF00";
    }
    if (c=="222104") return "62210482";
    if (c=="220301") return "6203017E";
    if (c=="22210E") return "62210E06";
    if (c=="221035") return "62103500";
    if (c=="22103B") return "62103B00";
    if (c=="22204C") return "62204C0320";
    if (c=="22202A") return "62202A0384";
    if (c=="22F477") return "62F4770547004800";
    if (c=="22202F") return "62202F0E4D";
    std::cerr<<"unexpected: "<<c<<"\n"; std::abort();
}
static bool exchangeCmd(const char* command,char* dest,size_t size,uint32_t gen,uint32_t cap) {
    assert(isBleGenLive(gen));
    if (gDrain.pending) return false;
    ++polls;
    string c(command);
    c.erase(std::remove(c.begin(),c.end(),' '),c.end());
    // Replay the 17:38 loss on return from 7E1. The late response must
    // never be consumed as OK for the first command of the recovery turn.
    if (!injected && (scenario=="latePrompt" || scenario=="noPrompt")
            && c=="ATSH7E0" && tx=="7E1") {
        injected=true;
        gDrain.timeout(gen,clockMs);
        delayedMs=scenario=="noPrompt"?0:cap+350U;
        clockMs+=cap;
        ++rejected;
        return false;
    }
    if ((scenario=="headerRetry" || scenario=="headerStuck") &&
            c=="ATSH7E0" && tx=="7E1" && slowHeaders<(scenario=="headerRetry"?2U:3U)) {
        assert(gLatePrompts==slowHeaders);
        ++slowHeaders;
        delayedMs=cap+300U;
        gDrain.timeout(gen,clockMs);
        clockMs+=cap;
        return false;
    }
    if (injected && scenario=="latePrompt" && restoreStep<3) {
        const char* restore[]={"ATFCSM0","ATSH7E0","ATCRA7E8"};
        assert(gLatePrompts==1 && c==restore[restoreStep]);
        ++restoreStep;
    }
    const bool inputs=c.size()>=8 && c.compare(c.size()-8,8,"F449F411")==0;
    if (inputs) {
        counts[c]++;
        c.resize(c.size()-8);
        assert(c==crec::FAST_QUERY || c==crec::CLUTCH_QUERY ||
               c==crec::HIGHWAY_QUERY || c==crec::TEMP_QUERY);
    }
    counts[c]++;
    const bool at=c.rfind("AT",0)==0;
    if (!at) {
        int idx=expectedRx(c);
        if (gVehicle->engine.reader==crec::Reader::Individual) {
            if (idx==0) {
                const bool common=c=="010C" || c=="010D" || c=="0105" || c=="0142";
                if (scenario.rfind("cdud",0)==0) {
                    assert(common || c=="22111A" || c=="2211BE" || c=="010F" ||
                           (tracing && (c=="221169" || c=="010B" || c=="0133" || c=="22113D")));
                } else assert(common || c=="015C" || c=="015E");
            } else assert(scenario=="obd4g" || scenario=="cdud4g");
        }
        static const char* const targets[]={"7E0","7E1","71D","755"};
        static const char* const replies[]={"7E8","7E9","787","7BF"};
        assert(tx==targets[idx] && rx==replies[idx]);
        if(idx!=2) assert(flowControl==(idx==3));
        if(c==crec::DIFF_QUERY) assert(!flowControl);
    }
    const auto key=c==crec::CLUTCH_QUERY?crec::FAST_QUERY:c;
    const auto& v=samples[key];
    unsigned t=at?140U:expectedRx(c)?180U:240U;
    if (!v.empty())t=v[rng()%v.size()];
    else t=t*3/4+rng()%(t/2+1);
    if (c=="222B032B04" || c=="22210E1035103B")t=groupedMs-50+rng()%101;
    if (scenario=="stress" && rng()%100<4)t=2100;
    if (scenario=="slow")t=t*5/4;
    if (inputs && scenario=="inputDelay")t+=50U;
    if ((scenario=="disconnect" && rng()%1000<3) || (scenario=="soak" && rng()%1000<2)) {
        connected=false; ++drops; clockMs+=std::min(100U,cap); return false;
    }
    clockMs+=std::min(cap,t);
    if (t>cap) {
        ++rejected;
        // This case models a slow adapter, which actually delivers its
        // prompt after t. The separate noPrompt case never delivers one.
        gDrain.timeout(gen,clockMs-cap);
        delayedMs=t;
        return false;
    }
    if (c.rfind("ATSH",0)==0) tx=c.substr(4);
    if (c.rfind("ATCRA",0)==0) rx=c.substr(5);
    if (c.rfind("ATFCSM",0)==0)flowControl=c.back()=='1';
    string result=at?"OK":answer(c);
    if (c==crec::HIGHWAY_QUERY && (scenario=="inputRetry" || scenario=="inputLost")) {
        const unsigned n=counts[c];
        if(n==1 || n==5) assert(!inputs);
        else if(n<=6) assert(inputs);
        if (n==4 || (n==6 && scenario=="inputLost")) result="NO DATA";
    }
    if (inputs) {
        if (scenario=="inputReject" || (scenario=="inputTemp" && c!=crec::TEMP_QUERY))
            result="7F2231";
        else if (scenario=="inputPartial") result+="F44926F411";
        else if (result.rfind("62",0)==0) result+="F44926F41120";
    }
    assert(result.size()<size);
    std::strcpy(dest,result.c_str());
    return true;
}

struct Stat {
    std::vector<unsigned> intervals;
    uint32_t last=0;
    unsigned calls=0, invalid=0;
    bool seen=false;
    void point(uint32_t now) {
        if(seen) intervals.push_back(now-last);
        last=now; seen=true; ++calls;
    }
    void print() {
        if (intervals.empty()) intervals.push_back(0);
        std::sort(intervals.begin(),intervals.end());
        size_t n=intervals.size();
        std::cout<<","<<calls<<","<<intervals[n/2]<<","<<intervals[(95*n-1)/100]<<","<<intervals.back()
            <<","<<std::count_if(intervals.begin(),intervals.end(),[](unsigned gap){return gap>1000;})<<","<<invalid;
    }
};
static std::map<string,Stat> data;
static void sendToMmi(const char* raw,size_t n,uint32_t now) {
    assert(n<511 && n && n==std::strlen(raw));
    assert(!std::strstr(raw,"pedal") && !std::strstr(raw,"throttle") && !std::strstr(raw,"inputs"));
    if(wire.is_open()) wire<<uint32_t(now-baseMs)<<" "<<pageIndex<<" "<<raw<<"\n";
    largest=std::max(largest,unsigned(n));
    std::istringstream fields(string(raw,n));string tok;
    fields>>tok;
    data[tok].point(now);
    if(tok!="CMD1")return;
    while (fields>>tok) {
        auto i=tok.find('=');
        if (i==string::npos)continue;
        const string name=tok.substr(0,i),val=tok.substr(i+1);
        if (val=="-") {++data[name].invalid;continue;}
        if (name=="fw" || name=="sid" || name=="src" || name=="menu" || name=="n" || name=="full")continue;
        const auto at=val.find('@');
        const uint32_t measured=now-(at==string::npos?0:std::stoul(val.substr(at+1)));
        if (data[name].seen && data[name].last==measured) continue;
        const string rawValue=val.substr(0,at);
        if(name=="gbx") assert(rawValue=="90");
        if(name=="diff") assert(rawValue=="26" || rawValue=="25");
        if(name=="rpm") assert(rawValue=="2048");
        if(name=="lvl") assert(rawValue=="2");
        data[name].point(measured);
    }
}
int main(int argc,char** argv){
    assert(argc>=5);
    int page=std::atoi(argv[1]);scenario=argv[2];unsigned duration=std::atoi(argv[3])*1000U;
    rng.seed(std::atoi(argv[4]));
    if(argc>5)groupedMs=std::atoi(argv[5]);
    if(argc>6){
        std::ifstream f(argv[6]);assert(f);
        string c;unsigned value;
        while(f>>c>>value)samples[c].push_back(value);
    }
    assert(page>=0 && page<=6 && groupedMs>50 && duration);
    if(const char* path=std::getenv("WIRE")) {
        wire.open(path);
        assert(wire);
    }
#ifndef CREC_DISABLE_HISTORY
    // Exercise the underlying motion groups separately from optional input rejection.
    if (scenario=="noInputs" || scenario=="recover" || scenario=="repeated") gLogQueue=false;
#endif
    if (scenario=="obd" || scenario=="obdPartial") gVehicle=crec::vehicleById("obd");
    if (scenario.rfind("cdud",0)==0)
        gVehicle=crec::vehicleById(scenario=="cdud4g" ? "cdud4g" : "cdud");
    if (scenario=="obd4g") gVehicle=crec::vehicleById("obd4g");
    resetPollTimers();gBridge.begin(2000000032111LL,300000001,"test-esp32c3","esp32c3-fixture");
    gTraceAir=scenario=="airFlags" || scenario=="airReject" || scenario=="airExpired";
    tracing=(gTraceAir && scenario!="airExpired") || scenario=="plainTrace" || scenario=="cdudTrace";
    uint32_t start=millis();
    while(millis()-start<duration) {
        if(!connected) {
            ++reconnects;
            char disc[96];
            size_t n=gBridge.formatDisconnectPacket(disc,sizeof(disc));
            assert(n>0);
            sendToMmi(disc,n,millis());
            for(auto& entry:data)entry.second.seen=false;
            clockMs+=4500; ++generation;
            connected=true;rx="7E8";tx="7E0";flowControl=false;gNeedObdReset=false;
            gBridge.startNewSession(); resetPollTimers();
        }
        uint32_t t=millis(),offset=t-start;
        static const crec::Page order[]={crec::START,crec::HIGHWAY,crec::ENGINE,crec::SPORT,crec::AIR,crec::BACKGROUND};
        gPageLease.page=page==6?order[(offset/(scenario=="scroll"?1300U:60000U))%6]:static_cast<crec::Page>(page);
        pageIndex=unsigned(gPageLease.page);
        gPageLease.lastMs=t;
        if(gNeedObdReset)++restores;
        pollCarTick();
        if (connected && !gNeedObdReset)assert(rx=="7E8" && tx=="7E0" && !flowControl);
        uint32_t elapsed=millis()-t;
        if (elapsed>TICK_BUDGET_MS)++late;
        maxTick=std::max(maxTick,elapsed);
#ifndef CREC_DISABLE_HISTORY
        if (gDriveLog.take(millis(),generation,connected))++driveReports;
#endif
        clockMs+=gFallback?25:5;
    }
    assert(!late && data["rpm"].calls>0 && data["CMD1"].calls>0);
    if (gVehicle->engine.reader==crec::Reader::Individual) {
        assert(!forced && !gFallback && data["spd"].calls && data["TRIP1"].calls);
        assert(data["cool"].calls && data["volt"].calls);
        assert(!data["rail"].calls && !data["knk"].calls && !data["clutch"].calls);
        if (scenario.rfind("cdud",0)==0) {
            assert(data["iat"].calls && !data["iat2"].calls && !data["lam"].calls);
            assert(!data["bst"].calls && !data["bstc"].calls);
            for (const auto* cmd:{"221169","010B","0133","22113D"})
                assert((counts[cmd]>0)==(scenario=="cdudTrace"));
        }
        if (scenario=="cdudPartial") {
            assert(!data["oil"].calls && !data["fuel"].calls);
            for (const auto* cmd:{"22111A","2211BE"})
                assert(counts[cmd] && counts[cmd]<=duration/30000+1);
        } else if (scenario=="obdPartial") {
            assert(!data["oil"].calls && !data["fuel"].calls);
            assert(counts["015C"] && counts["015C"]<=duration/30000+1);
            assert(counts["015E"] && counts["015E"]<=duration/30000+1);
        } else assert(data["oil"].calls && data["fuel"].calls);
        if (scenario=="obd4g" || scenario=="cdud4g") {
            assert(data["gbx"].calls && data["diff"].calls && data["airp"].calls);
        } else {
            assert(!data["gbx"].calls && !data["diff"].calls && !data["airp"].calls);
            assert(!data["spd"].invalid && !data["rpm"].invalid);
        }
    }
    if (scenario=="airFlags") assert(counts[crec::AIR_FLAGS_QUERY]>1);
    else if (scenario=="airReject") {
        assert(counts[crec::AIR_FLAGS_QUERY]==1 && !gAirFlagsSupported);
        assert(counts[crec::AIR_QUERY]>1 && data["lvl"].calls>1);
    } else assert(counts[crec::AIR_FLAGS_QUERY]==0);
    if(scenario=="normal" || scenario=="partial" || scenario=="reject") {
        assert(!forced && data["gbx"].calls && data["diff"].calls);
        if(scenario=="partial" || scenario=="reject") {
            assert(counts[crec::DIFF_QUERY]==1 && counts["222B03"] && counts["222B04"]);
#ifndef CREC_DISABLE_HISTORY
            assert(counts[crec::DRIVE_QUERY]==1 && counts["22210E"] && driveReports);
#endif
        }
    }
    if(scenario=="recover" || scenario=="repeated") {
        assert(!forced && !reconnects && !gFallback && counts[crec::FAST_QUERY]>0);
        for (const auto* query : {crec::HIGHWAY_QUERY,crec::CLUTCH_QUERY}) {
            if (scenario=="recover") assert(counts[query]>5);
            else assert(counts[query]==5);
        }
        if (scenario=="recover") assert(counts[crec::AIR_QUERY]>5 && data["lvl"].calls>4);
        else assert(counts[crec::AIR_QUERY]==5);
        assert(data["clutch"].invalid && data["clutch"].calls>=3);
    }
    if(scenario=="reject") {
        assert(counts[crec::AIR_QUERY]==1);
        for(const auto* query : {crec::HIGHWAY_QUERY,crec::CLUTCH_QUERY}) {
            const auto extended=counts[string(query)+"F449F411"];
            assert(extended<=1 && counts[query]==1+extended);
        }
    }
    if (scenario=="latePrompt")
        assert(injected && restoreStep==3 && gLatePrompts==1 && !forced && !reconnects);
    if (scenario=="headerRetry")
        assert(slowHeaders==2 && gLatePrompts==2 && !forced && !reconnects);
    if (scenario=="headerStuck")
        assert(slowHeaders==3 && forced==1 && reconnects==1);
    if (scenario=="noPrompt")
        assert(injected && gMissingPrompts==1 && forced==1 && reconnects==1);
    if(scenario=="soak")assert(drops && reconnects);
#ifndef CREC_DISABLE_HISTORY
    if (scenario=="normal" || scenario=="noInputs" || scenario.rfind("input",0)==0) {
        const unsigned temp=counts[string(crec::TEMP_QUERY)+"F449F411"];
        const unsigned fast=counts[string(crec::FAST_QUERY)+"F449F411"]+
            counts[string(crec::CLUTCH_QUERY)+"F449F411"]+counts[string(crec::HIGHWAY_QUERY)+"F449F411"];
        assert(!forced && !gFallback && data["oil"].calls && data["rpm"].calls);
        if (scenario=="noInputs") assert(!fast && !temp && !gInputsValid);
        else if (scenario=="inputReject" || scenario=="inputPartial")
            assert(fast==3 && temp==1 && !gInputsValid && data["clutch"].calls);
        else {
            assert(gInputsValid && gInputs.pedal==38 && gInputs.throttle==32);
            if (scenario=="inputLost") {
                assert(counts[string(crec::HIGHWAY_QUERY)+"F449F411"]==4);
                assert(temp>5 && data["clutch"].calls && gHighwayGroup.state==crec::OptionalGroup::Working);
            } else if (scenario=="inputTemp") assert(fast==3 && temp>5 && data["clutch"].calls);
            else assert(fast>5 && !temp);
        }
    }
#endif
    std::cout<<page<<","<<scenario<<","<<duration/1000<<","<<polls<<","<<maxTick
             <<","<<late<<","<<restores<<","<<reconnects<<","<<forced
             <<","<<drops<<","<<rejected<<","<<driveReports<<","<<largest;
    for (const auto key:{"CMD1","rpm","oil","knk","gbx","diff","tcu","airp","lvl","lam","clutch","TRIP1"}) data[key].print();
    std::cout<<","<<counts["222B032B04"]<<","<<counts["22210E1035103B"]<<"\n";
}
