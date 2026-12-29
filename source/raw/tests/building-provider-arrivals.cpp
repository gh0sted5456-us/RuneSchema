#include "Runtime/BuildingPolicy/ProviderArrivals.h"
#include <cassert>
#include <set>
#include <thread>
#include <vector>

int main(){
    using Queue=PS::Buildings::ProviderArrivals<int>;
    Queue queue;std::vector<int> added;std::set<int> ready,destroyed;
    const auto settle=[&](int key,unsigned& tries){
        if(destroyed.contains(key))return true;
        if(!ready.contains(key)&&++tries<3)return false;
        added.push_back(key);return true;
    };
    // Nothing waiting: settle is never called, so an idle update costs one load.
    unsigned calls=0;queue.Drain([&](int,unsigned&){++calls;return true;});
    assert(calls==0&&!queue.Pending());

    // A provider that appears long after startup is delivered once.
    ready={7};assert(queue.Push(7)&&queue.Push(7)&&queue.Pending());
    queue.Drain(settle);queue.Drain(settle);
    assert(added==std::vector<int>{7}&&!queue.Pending());

    // One that is not ready stays queued without holding up the others.
    added.clear();ready={2};queue.Push(1);queue.Push(2);queue.Drain(settle);
    assert(added==std::vector<int>{2}&&queue.Pending());
    ready.insert(1);queue.Drain(settle);
    assert((added==std::vector<int>{2,1})&&!queue.Pending());

    // Tries survive between drains, so a caller can stop waiting.
    added.clear();ready.clear();queue.Push(3);
    queue.Drain(settle);queue.Drain(settle);assert(added.empty()&&queue.Pending());
    queue.Drain(settle);assert(added==std::vector<int>{3}&&!queue.Pending());

    // Destroyed while waiting: dropped, never added. The same key may arrive again.
    added.clear();queue.Push(4);queue.Drain(settle);destroyed={4};queue.Drain(settle);
    assert(added.empty()&&!queue.Pending());
    destroyed.clear();ready={4};queue.Push(4);queue.Drain(settle);assert(added==std::vector<int>{4});

    // Arrivals pushed from inside settle wait for the next drain and are not doubled.
    calls=0;queue.Push(5);
    queue.Drain([&](int key,unsigned&){++calls;assert(key==5);queue.Push(5);queue.Push(6);return false;});
    assert(calls==1&&queue.Pending());
    std::vector<int> order;queue.Drain([&](int key,unsigned&){order.push_back(key);return true;});
    assert((order==std::vector<int>{5,6})&&!queue.Pending());

    // Bounded.
    for(int i=0;i<static_cast<int>(Queue::Maximum);++i)assert(queue.Push(i));
    assert(!queue.Push(-1)&&queue.Push(0));
    queue.Clear();assert(!queue.Pending()&&queue.Push(-1));queue.Clear();

    // Loading threads push while the game thread drains. Nothing is lost or doubled.
    std::multiset<int> seen;const auto take=[&](int key,unsigned&){seen.insert(key);return true;};
    {
        std::vector<std::jthread> loaders;
        for(int t=0;t<4;++t)loaders.emplace_back([&queue,t]{for(int i=0;i<500;++i)while(!queue.Push(t*500+i))std::this_thread::yield();});
        for(int i=0;i<200;++i)queue.Drain(take);
    }
    queue.Drain(take);
    assert(seen.size()==2000&&std::set<int>(seen.begin(),seen.end()).size()==2000&&!queue.Pending());
}
