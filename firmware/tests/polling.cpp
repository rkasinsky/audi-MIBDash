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
static bool traceActive() { return false; }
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
#include "sched.inc"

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
    ++polls;
    string c(command);
    c.erase(std::remove(c.begin(),c.end(),' '),c.end());
    counts[c]++;
    const bool at=c.rfind("AT",0)==0;
    if (!at) {
        int idx=expectedRx(c);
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
    if ((scenario=="disconnect" && rng()%1000<3) || (scenario=="soak" && rng()%1000<2)) {
        connected=false; ++drops; clockMs+=std::min(100U,cap); return false;
    }
    clockMs+=std::min(cap,t);
    if (t>cap) { ++rejected; return false; }
    if (c.rfind("ATSH",0)==0) tx=c.substr(4);
    if (c.rfind("ATCRA",0)==0) rx=c.substr(5);
    if (c.rfind("ATFCSM",0)==0)flowControl=c.back()=='1';
    string result=at?"OK":answer(c);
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
    resetPollTimers();gBridge.begin(2000000032111LL,300000001,"test-esp32c3","esp32c3-fixture");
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
    if(scenario=="reject") assert(counts[crec::AIR_QUERY]==1 && counts[crec::HIGHWAY_QUERY]==1 && counts[crec::CLUTCH_QUERY]==1);
    if(scenario=="soak")assert(drops && reconnects);
    std::cout<<page<<","<<scenario<<","<<duration/1000<<","<<polls<<","<<maxTick
             <<","<<late<<","<<restores<<","<<reconnects<<","<<forced
             <<","<<drops<<","<<rejected<<","<<driveReports<<","<<largest;
    for (const auto key:{"CMD1","rpm","oil","knk","gbx","diff","tcu","airp","lvl","lam","clutch","TRIP1"}) data[key].print();
    std::cout<<","<<counts["222B032B04"]<<","<<counts["22210E1035103B"]<<"\n";
}
