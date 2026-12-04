#pragma once
#include "Entity.h"
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
namespace nova::core {
class World {
 struct Slot{std::uint32_t generation=1;bool alive=false;};
 struct IPool{virtual ~IPool()=default;virtual void erase(Entity)=0;};
 template<class T>struct Pool final:IPool{
  std::unordered_map<Entity,T,EntityHash> values;
  void erase(Entity e)override{values.erase(e);}
 };
public:
 World()=default; World(const World&)=delete; World& operator=(const World&)=delete;
 Entity create(){
  std::uint32_t i;
  if(!free_.empty()){i=free_.back();free_.pop_back();}
  else{if(slots_.size()>=Entity::InvalidIndex)throw std::overflow_error("Entity index exhausted");i=static_cast<std::uint32_t>(slots_.size());slots_.push_back({});}
  auto& s=slots_[i];s.alive=true;if(!s.generation)s.generation=1;++alive_;return {i,s.generation};
 }
 bool valid(Entity e)const noexcept{return e.index<slots_.size()&&e.generation&&slots_[e.index].alive&&slots_[e.index].generation==e.generation;}
 bool destroy(Entity e){if(!valid(e))return false;for(auto& p:pools_)p.second->erase(e);auto& s=slots_[e.index];s.alive=false;if(++s.generation==0)s.generation=1;free_.push_back(e.index);--alive_;return true;}
 std::size_t entityCount()const noexcept{return alive_;}
 template<class T,class...A>T& emplace(Entity e,A&&...a){require(e);auto r=pool<T>().values.emplace(std::piecewise_construct,std::forward_as_tuple(e),std::forward_as_tuple(std::forward<A>(a)...));if(!r.second)throw std::logic_error("Component already exists");return r.first->second;}
 template<class T>T& set(Entity e,T v){require(e);return pool<T>().values.insert_or_assign(e,std::move(v)).first->second;}
 template<class T>T* get(Entity e)noexcept{if(!valid(e))return nullptr;auto*p=find<T>();if(!p)return nullptr;auto i=p->values.find(e);return i==p->values.end()?nullptr:&i->second;}
 template<class T>const T* get(Entity e)const noexcept{if(!valid(e))return nullptr;auto*p=find<T>();if(!p)return nullptr;auto i=p->values.find(e);return i==p->values.end()?nullptr:&i->second;}
 template<class T>bool has(Entity e)const noexcept{return get<T>(e)!=nullptr;}
 template<class T>bool remove(Entity e){if(!valid(e))return false;auto*p=find<T>();return p&&p->values.erase(e)!=0;}
 template<class T,class F>void each(F&&f){auto*p=find<T>();if(!p)return;for(auto&v:p->values)if(valid(v.first))f(v.first,v.second);}
 void clear(){for(std::size_t i=0;i<slots_.size();++i){auto&s=slots_[i];if(!s.alive)continue;Entity e{static_cast<std::uint32_t>(i),s.generation};for(auto&p:pools_)p.second->erase(e);s.alive=false;if(++s.generation==0)s.generation=1;}free_.clear();for(std::size_t i=0;i<slots_.size();++i)free_.push_back(static_cast<std::uint32_t>(i));alive_=0;}
private:
 void require(Entity e)const{if(!valid(e))throw std::invalid_argument("Invalid entity handle");}
 template<class T>Pool<T>& pool(){auto k=std::type_index(typeid(T));auto i=pools_.find(k);if(i==pools_.end()){auto p=std::make_unique<Pool<T>>();auto*r=p.get();pools_.emplace(k,std::move(p));return *r;}return *static_cast<Pool<T>*>(i->second.get());}
 template<class T>Pool<T>* find()noexcept{auto i=pools_.find(std::type_index(typeid(T)));return i==pools_.end()?nullptr:static_cast<Pool<T>*>(i->second.get());}
 template<class T>const Pool<T>* find()const noexcept{auto i=pools_.find(std::type_index(typeid(T)));return i==pools_.end()?nullptr:static_cast<const Pool<T>*>(i->second.get());}
 std::vector<Slot>slots_;std::vector<std::uint32_t>free_;std::unordered_map<std::type_index,std::unique_ptr<IPool>>pools_;std::size_t alive_=0;
};
}