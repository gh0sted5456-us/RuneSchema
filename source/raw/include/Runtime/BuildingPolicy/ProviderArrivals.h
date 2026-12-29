#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <utility>
#include <vector>

namespace PS::Buildings {
// Provider actors noticed while the engine constructs them. Push is safe on any
// thread because levels also load off the game thread. Drain runs on the game thread.
// Portable (no Unreal types) so it can be tested without the game.
template<class Key>
class ProviderArrivals {
 struct Entry {Key key;unsigned tries=0;};
 std::mutex gate;
 std::vector<Entry> waiting;
 std::atomic<bool> pending{false};
public:
 static constexpr std::size_t Maximum=4096;
 bool Pending()const noexcept{return pending.load(std::memory_order_acquire);}
 // False when the queue is full. A key that already waits is kept once.
 bool Push(Key key){
  std::lock_guard lock(gate);
  if(std::any_of(waiting.begin(),waiting.end(),[&](const Entry& entry){return entry.key==key;}))return true;
  if(waiting.size()>=Maximum)return false;
  waiting.push_back({std::move(key)});pending.store(true,std::memory_order_release);return true;
 }
 // settle(key,tries) returns false to be asked again in the next Drain. It runs
 // without the lock: Blueprint calls may construct, and so push, more actors.
 template<class Settle> void Drain(Settle&& settle){
  if(!Pending())return;
  std::vector<Entry> batch;{std::lock_guard lock(gate);batch.swap(waiting);}
  std::erase_if(batch,[&](Entry& entry){return settle(std::as_const(entry.key),entry.tries);});
  std::lock_guard lock(gate);
  for(auto& entry:waiting)if(std::none_of(batch.begin(),batch.end(),[&](const Entry& kept){return kept.key==entry.key;}))batch.push_back(std::move(entry));
  waiting=std::move(batch);pending.store(!waiting.empty(),std::memory_order_release);
 }
 void Clear(){std::lock_guard lock(gate);waiting.clear();pending.store(false,std::memory_order_release);}
};
}
