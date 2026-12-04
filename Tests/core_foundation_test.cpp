#include "Core/Engine.h"
#include <any>
#include <cassert>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
struct TransformComponent{float x=0,y=0;};
struct TestEvent{int value=0;};
class TestSubsystem final:public nova::core::ISubsystem{
 int&updates_;int&shutdowns_;
public:TestSubsystem(int&u,int&s):updates_(u),shutdowns_(s){}
 std::string_view name()const noexcept override{return "TestSubsystem";}
 bool initialize(nova::core::SubsystemContext&context)override{auto e=context.world.create();context.world.emplace<TransformComponent>(e,TransformComponent{2,4});return true;}
 void update(float dt)override{assert(dt>=0&&dt<=0.25f);++updates_;}
 void shutdown()noexcept override{++shutdowns_;}
};
int main(){
 nova::core::Engine engine;int updates=0,shutdowns=0;
 assert(engine.registerSubsystem(std::make_unique<TestSubsystem>(updates,shutdowns)));
 assert(!engine.registerSubsystem(std::make_unique<TestSubsystem>(updates,shutdowns)));
 assert(engine.initialize(2));
 assert(engine.world().entityCount()==1);
 assert(engine.update(0.016f)&&updates==1);
 assert(!engine.update(std::nanf("")));
 auto entity=engine.world().create();auto&component=engine.world().emplace<TransformComponent>(entity);component.x=3;
 assert(engine.world().get<TransformComponent>(entity)->x==3);
 auto stale=entity;assert(engine.world().destroy(entity));assert(!engine.world().valid(stale));
 auto&reflection=engine.reflection();reflection.registerType<TransformComponent>("Transform").property("x",&TransformComponent::x).property("y",&TransformComponent::y);
 TransformComponent value{1,2};auto*descriptor=reflection.find<TransformComponent>();assert(descriptor&&descriptor->findProperty("x"));
 auto*property=descriptor->findProperty("x");assert(std::any_cast<float>(property->get(&value))==1);
 assert(property->set(&value,std::any(8.0f))&&value.x==8);assert(!property->set(&value,std::any(std::string("bad"))));
 int received=0;auto token=engine.events().subscribe<TestEvent>([&](const TestEvent&e){received+=e.value;});
 engine.events().publish(TestEvent{4});assert(received==4);assert(engine.events().unsubscribe<TestEvent>(token));
 auto future=engine.jobs().submit([]{return 42;});assert(future.get()==42);
 engine.shutdown();assert(engine.state()==nova::core::EngineState::Stopped&&shutdowns==1);
 std::cout<<"Novaingine core foundation tests passed\n";return 0;
}