#pragma once
#include "EventBus.h"
#include "JobSystem.h"
#include "Reflection.h"
#include "World.h"
#include <string_view>
namespace nova::core{
struct SubsystemContext{EventBus&events;JobSystem&jobs;World&world;ReflectionRegistry&reflection;};
class ISubsystem{
public:virtual~ISubsystem()=default;virtual std::string_view name()const noexcept=0;virtual bool initialize(SubsystemContext&)=0;virtual void update(float)=0;virtual void shutdown()noexcept=0;
};
}