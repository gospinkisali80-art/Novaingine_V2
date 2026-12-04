#pragma once
#include <any>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
namespace nova::core {
struct PropertyDescriptor { std::string name; std::type_index valueType{typeid(void)}; std::function<std::any(const void*)> get; std::function<bool(void*,const std::any&)> set; bool isReadOnly()const noexcept{return !set;} };
struct TypeDescriptor { std::string name; std::type_index cppType{typeid(void)}; std::vector<PropertyDescriptor> properties; const PropertyDescriptor* findProperty(const std::string& n)const noexcept{for(const auto&p:properties)if(p.name==n)return &p;return nullptr;} };
template<class T>class TypeBuilder{
public: explicit TypeBuilder(TypeDescriptor&d):d_(d){}
 template<class F>TypeBuilder&property(std::string n,F T::*m){ensure(n);PropertyDescriptor p;p.name=std::move(n);p.valueType=std::type_index(typeid(F));p.get=[m](const void*x)->std::any{return x?std::any(static_cast<const T*>(x)->*m):std::any{};};p.set=[m](void*x,const std::any&v){if(!x)return false;auto*q=std::any_cast<F>(&v);if(!q)return false;static_cast<T*>(x)->*m=*q;return true;};d_.properties.push_back(std::move(p));return *this;}
 template<class F,class G>TypeBuilder&readOnlyProperty(std::string n,G getter){ensure(n);PropertyDescriptor p;p.name=std::move(n);p.valueType=std::type_index(typeid(F));p.get=[getter=std::move(getter)](const void*x)->std::any{return x?std::any(getter(*static_cast<const T*>(x))):std::any{};};d_.properties.push_back(std::move(p));return *this;}
private:void ensure(const std::string&n)const{if(n.empty())throw std::invalid_argument("Empty reflected property");if(d_.findProperty(n))throw std::logic_error("Duplicate reflected property: "+n);}TypeDescriptor&d_;
};
class ReflectionRegistry{
public:
 template<class T>TypeBuilder<T>registerType(std::string n){if(n.empty())throw std::invalid_argument("Empty reflected type name");auto k=std::type_index(typeid(T));auto i=types_.find(k);if(i!=types_.end()){if(i->second->name!=n)throw std::logic_error("Type already registered under a different name");return TypeBuilder<T>(*i->second);}if(names_.count(n))throw std::logic_error("Reflection name already registered: "+n);auto d=std::make_unique<TypeDescriptor>();d->name=std::move(n);d->cppType=k;auto*r=d.get();names_.emplace(r->name,r);types_.emplace(k,std::move(d));return TypeBuilder<T>(*r);}
 template<class T>const TypeDescriptor*find()const noexcept{auto i=types_.find(std::type_index(typeid(T)));return i==types_.end()?nullptr:i->second.get();}
 const TypeDescriptor*find(const std::string&n)const noexcept{auto i=names_.find(n);return i==names_.end()?nullptr:i->second;}
 std::size_t typeCount()const noexcept{return types_.size();}
private:std::unordered_map<std::type_index,std::unique_ptr<TypeDescriptor>>types_;std::unordered_map<std::string,TypeDescriptor*>names_;
};
} // namespace nova::core
