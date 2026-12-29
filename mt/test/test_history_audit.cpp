#include "history_audit.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using namespace mts::history_audit;
unsigned count;
void check(bool ok) { if (!ok) std::abort(); ++count; }
int main() {
    Set s{};
    const Payload a{11,17,3,4},b{11,19,3,4};
    check(s.observe(0,1,a)==Result::Invalid);
    check(s.observe(1,0,a)==Result::Invalid);
    check(s.observe(1,1,{11,17,-1,4})==Result::Invalid);
    for (unsigned i=1;i<=kWays;i++) check(s.observe(i,10,a)==Result::Cold);
    for (unsigned i=1;i<=kWays;i++) check(s.observe(i,11,a)==Result::Same);
    check(s.observe(1,11,b)==Result::Repeated);
    check(s.observe(1,12,a)==Result::Different);
    check(s.observe(1,13,{11,17,4,4})==Result::Different);
    s.inUse.test_and_set();
    check(s.observe(1,14,a)==Result::Busy);
    s.inUse.clear();
    check(s.observe(1,15,{11,17,4,4})==Result::Same);
    check(s.observe(9,16,a)==Result::Collision);
    check(s.observe(1,17,a)==Result::Collision);
    check(s.observe(9,18,b)==Result::Different);
    Counts c{};
    c.add(Result::Same,Result::Different);
    c.add(Result::Busy,Result::Same);
    c.add(Result::Collision,Result::Different);
    c.add(Result::Repeated,Result::Cold);
    check(c.oldBusy==1 && c.oldCollision==1 && c.oldRepeat==1 && c.conflicts==1);
    check(c.recovered==2 && c.recoveredDifferent==1 && c.cold==1);
    check(pack(45,64)==(64ULL<<32)+45);
    Set shared{};
    std::atomic<unsigned> wrong{0}, pairedCount{0}, busy{0};
    std::vector<std::thread> threads;
    for(unsigned i=1;i<=8;i++) threads.emplace_back([&,i] {
        for(unsigned j=1;j<=50000;j++) {
            const auto r=shared.observe(i,j,{i,2*i,1,1});
            if (r==Result::Busy) ++busy;
            else if (r==Result::Same) ++pairedCount;
            else if (r!=Result::Cold) ++wrong;
        }
    });
    for(auto& t:threads)t.join();
    check(wrong.load()==0 && pairedCount.load()>0);
    check(busy.load()+pairedCount.load()>=400000-8);
    Set replay{};
    Reference previous{};
    Counts proof{};
    check(replay.observe(123,10,a,100,&previous)==Result::Cold && !previous.seq);
    replay.inUse.test_and_set();
    check(replay.observe(123,11,b,101,&previous)==Result::Busy && !previous.seq);
    replay.inUse.clear();
    auto r=replay.observe(123,12,b,102,&previous);
    check(r==Result::Different && previous.seq==10 && previous.observation==100);
    proof.add(Result::Same,r,{11,101},previous);
    check(proof.olderDiff==1 && !proof.identicalDiff);
    r=replay.observe(123,13,b,103,&previous);
    proof.add(Result::Same,r,{12,102},previous);
    check(proof.conflicts==1 && previous.observation==102);
    proof.add(Result::Same,Result::Different,{12,102},{12,102});
    proof.add(Result::Same,Result::Different,{12,102},{12,109});
    proof.add(Result::Same,Result::Different,{12,102},{13,103});
    check(proof.identicalDiff==1 && proof.otherDiff==1 && proof.newerDiff==1 && proof.conflicts==4);
    std::printf("PASS %u tests. 400000 concurrent observations, incorrect=%u, busy=%u\n",count,wrong.load(),busy.load());
}
