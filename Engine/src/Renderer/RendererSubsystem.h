#pragma once
#include "../Core/Subsystem.h"
#include "Renderer.h"
namespace nova::core{
class RendererSubsystem final:public ISubsystem{
public:explicit RendererSubsystem(::Renderer&r):renderer_(r){}
 std::string_view name()const noexcept override{return "Renderer";}
 bool initialize(SubsystemContext&)override{initialized_=renderer_.isInitialized()||renderer_.initialize();return initialized_;}
 void update(float)override{}
 void shutdown()noexcept override{if(initialized_&&renderer_.isInitialized())renderer_.shutdown();initialized_=false;}
private:
 ::Renderer& renderer_;
 bool initialized_=false;
};
} // namespace nova::core
