# Novaingine Core Architecture — Integration V2

This stage connects the first core framework to the current engine without replacing working native systems.

## Integrated systems

- The existing GLES Renderer is registered as an Engine subsystem. Its initialization and shutdown are owned by the core manager and must execute on the active render thread.
- The existing nova::Scene remains authoritative during the compatibility period. SceneCompatibilitySubsystem mirrors legacy scene objects into the engine-owned ECS World during each engine frame update.
- Each mirrored object receives a generational Entity plus SceneObjectLinkComponent, TransformComponent, MaterialComponent and MeshComponent metadata.
- The compatibility bridge retains the legacy scene object ID, so JNI, renderer, sculpting, GLB animation and editor operations continue to address the same existing objects.
- Reflection registers Vec3, Transform, Color, Material, Camera, Mesh, SceneObject and bridge component types. Mesh counts and validity are read-only properties.
- The core Engine owns the ECS World, reflection registry, typed EventBus and joinable JobSystem.
- Engine shutdown stops and joins managed jobs before subsystem teardown, then clears ECS entities and event subscriptions.

## Migration boundary

The ECS is currently a synchronized compatibility representation. It is not yet the authoritative scene database, and the renderer still draws the legacy Scene. This is deliberate: existing save/load, undo/redo, sculpt, GLB animation and editor operations must remain intact while each system is migrated individually.

MeshComponent stores a legacy object ID and geometry metadata. It does not duplicate large mesh buffers. Future resource handles will replace this bridge metadata.

## Managed and legacy workers

The Engine JobSystem is available to new CPU-only asynchronous tasks. It uses joinable workers and futures. Jobs must not call GLES or directly mutate render-thread-owned scene/renderer state.

The existing sculpt queue/worker is intentionally unchanged in this integration stage. Its back-pressure, stroke-boundary and drain behavior remain intact. A later migration must add cancellation, stop and join semantics and prove sculpt ordering and undo snapshots remain correct before replacing it.

## Reflection

Native math, scene, mesh and camera types are registered by registerNovaEngineTypes. Mutable member properties use exact C++ field types. Mesh metrics are read-only. The Details panel does not yet automatically generate controls from reflection; this commit supplies the metadata registry.

## Verification

Host tests cover engine lifecycle, ECS entity/component storage, reflection of Transform/Mesh/Material/Camera, read-only Mesh metrics, legacy Scene-to-ECS synchronization and deletion, typed events and managed jobs.

Android CI compiles the native renderer/JNI integration and assembles the debug APK. Physical-device testing of editor gestures, Play mode, GLB animation, sculpting and Meshy3D round trips remains necessary.
