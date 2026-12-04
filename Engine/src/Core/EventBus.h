#pragma once
#include <cstdint>
#include <functional>
#include <mutex>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
namespace nova::core {
class EventBus{
 struct Listener{std::uint64_t id;std::function<void(const void*)>call;};
public:
 using Subscription=std::uint64_t;
 template<class E,class F>Subscription subscribe(F&&f){std::lock_guard<std::mutex>l(mutex_);auto id=next_++;Listener x{id,[fn=std::forward<F>(f)](const void*p)mutable{fn(*static_cast<const E*>(p));}};listeners_[std::type_index(typeid(E))].push_back(std::move(x));return id;}
 template<class E>bool unsubscribe(Subscription id){std::lock_guard<std::mutex>l(mutex_);auto i=listeners_.find(std::type_index(typeid(E)));if(i==listeners_.end())return false;auto&v=i->second;for(auto p=v.begin();p!=v.end();++p)if(p->id==id){v.erase(p);if(v.empty())listeners_.erase(i);return true;}return false;}
 template<class E>void publish(const E&e)const{std::vector<std::function<void(const void*)>>calls;{std::lock_guard<std::mutex>l(mutex_);auto i=listeners_.find(std::type_index(typeid(E)));if(i==listeners_.end())return;for(const auto&x:i->second)calls.push_back(x.call);}for(const auto&f:calls)f(&e);}
 void clear(){std::lock_guard<std::mutex>l(mutex_);listeners_.clear();}
private:mutable std::mutex mutex_;mutable std::unordered_map<std::type_index,std::vector<Listener>>listeners_;Subscription next_=1;
};
}