#pragma once
#include "../Core/Subsystem.h"
#include "Renderer.h"

namespace nova::core {

// Owns the GLES renderer lifecycle. Initialization and cleanup must run on
// the render thread with a current EGL/OpenGL ES context.
class RendererSubsystem final : public ISubsystem {
public:
    explicit RendererSubsystem(::Renderer& renderer) : renderer_(renderer) {}

    std::string_view name() const noexcept override {
        return "Renderer";
    }

    bool initialize(SubsystemContext&) override {
        initialized_ = renderer_.isInitialized() || renderer_.initialize();
        return initialized_;
    }

    void update(float) override {}

    void shutdown() noexcept override {
        if (!initialized_) return;

        // Android may destroy its EGL context before native library teardown.
        // GLES object deletion is only valid while a context is current.
        if (glGetString(GL_VERSION) != nullptr && renderer_.isInitialized()) {
            renderer_.shutdown();
        }
        initialized_ = false;
    }

private:
    ::Renderer& renderer_;
    bool initialized_ = false;
};

} // namespace nova::core
