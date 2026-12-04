# Novaingine Core Architecture — Foundation V1

This is an isolated C++ core framework. Existing renderer, scene, physics, sculpting and GLB implementations are not yet migrated to it.

## Modules

- Core/Engine: central lifecycle manager and subsystem orchestration.
- Core/Subsystem: explicit initialize, update and reverse-order shutdown contract.
- Core/Entity and Core/World: generation-checked entity handles and typed component pools.
- Core/Reflection: type registry and type-checked member properties.
- Core/EventBus: typed synchronous events; callbacks run outside the registry lock.
- Core/JobSystem: joinable worker pool and future-based task submission.

## Threading and ownership

- World and ReflectionRegistry are not internally synchronized. Mutate them on the engine/game thread or protect access at a higher layer.
- EventBus protects its listener registry. Events are delivered synchronously on the publishing thread.
- Jobs run on worker threads. They must not call OpenGL or directly mutate render-thread-owned objects.
- Subsystems initialize in registration order and shut down in reverse order.
- Failed initialization cleans up the failing subsystem and all earlier initialized subsystems.

## Integration sequence

1. Compile and test this layer independently.
2. Add an engine-owned World and register reflected component types.
3. Wrap the current scene and renderer in adapters without deleting them.
4. Migrate one subsystem at a time.
5. Replace the detached sculpt worker only after its queue and data ownership are covered by tests.
6. Migrate SceneObject data to entities/components only after editor, save/load, GLB and play-mode parity tests pass.

## Non-goals

This change does not replace Scene or Renderer, change JNI behavior, migrate the project file format, or claim a production-ready lock-free ECS or reflection serializer.

## Host test command

    g++ -std=c++17 -Wall -Wextra -Werror -pedantic -pthread -I Engine/src Tests/core_foundation_test.cpp Engine/src/Core/Engine.cpp -o core_foundation_test
    ./core_foundation_test
