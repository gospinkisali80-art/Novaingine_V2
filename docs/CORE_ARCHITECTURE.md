# Novaingine Core Architecture — ECS Integration V3

This document describes the current integration of the core framework into the Android native engine. The migration is intentionally incremental: the legacy Scene API, JNI object IDs, GLB animation assets, sculpting data and renderer GPU buffers remain compatible while the ECS becomes the editor-facing data model.

## Runtime ownership

- The core Engine owns the ECS World, reflection registry, EventBus and joinable JobSystem.
- RendererSubsystem owns the existing GLES Renderer lifecycle. Its initialize/shutdown operations must execute on the GL render thread while the correct EGL context is current.
- SceneCompatibilitySubsystem synchronizes the legacy Scene, custom mesh store and active Camera with the ECS each engine frame.
- The renderer receives a Scene snapshot assembled from ECS component data. Stable legacy object IDs are preserved so existing GPU mesh buffers and GLB bindings continue to resolve.

## ECS components

| Component | Current responsibility |
|---|---|
| SceneObjectLinkComponent | Legacy object ID, name, primitive, draw order, visibility, shadow and selection state |
| TransformComponent | Local transform; editor transform operations read/write this component |
| MaterialComponent | Base color, roughness, metallic and object color; edits synchronize back to the scene and renderer snapshot |
| MeshComponent | Custom mesh flag, vertex/index metadata and MeshResourceHandle |
| MeshResourceHandle | Resolves a custom mesh by stable object/asset ID in the existing custom-mesh store |
| CameraComponent | Active Camera value mirrored bidirectionally with the existing native camera |
| HierarchyComponent | Generational parent entity and child entity references |

The mesh bridge intentionally references existing mesh storage instead of copying large mesh buffers. SceneCompatibilityAdapter::resolveMesh validates the component handle and returns the current mesh resource for the requested entity.

## Editor transform flow

1. JNI editor transform operations resolve the selected legacy ID to its ECS Entity.
2. The operation mutates TransformComponent.
3. The compatibility adapter detects the ECS-side change and copies it to the legacy Scene for existing consumers.
4. Rendering builds its frame Scene snapshot from ECS Transform, Material and object-link components.
5. Scene save and undo snapshots first synchronize ECS edits to the legacy scene representation.

Legacy editor code that still modifies SceneObject continues to be detected and mirrored into ECS. If legacy and ECS data are both changed for the same object within one synchronization interval, legacy data wins to preserve existing editor behavior.

## Rendering and asset compatibility

The Renderer continues to use the existing Scene rendering API, but its input is now a per-frame snapshot constructed from ECS data rather than the legacy Scene directly. The snapshot preserves object IDs and draw order. Custom mesh handles are validated against the current custom-mesh store; GLB importer and sculpt code continue to upload/update renderer buffers using those same IDs.

MaterialComponent carries the current native Material value. Texture/sampler handles and a full PBR texture resource database are not yet part of Material.

## Camera and hierarchy

The active native Camera is represented by a CameraComponent entity and synchronized bidirectionally. Camera property reflection is available.

HierarchyComponent stores cycle-checked parent/child references. Relationships can be serialized and restored. Parent-local transform propagation, hierarchy-aware gizmo editing and hierarchy UI are not yet complete; current scene rendering uses each object's TransformComponent value as its render transform.

## Project persistence and undo/redo

- .nova project files are now written as NOVA_PROJECT 6.
- Version 6 adds hierarchy parent links after scene-object records.
- Versions 2–5 and legacy NOVA_SCENE 1 remain accepted by the loader.
- Transform and Material ECS changes are synchronized before saving and before recording undo snapshots.
- Undo/redo snapshots carry hierarchy links as well as existing scene, custom mesh, sculpt and GLB data.
- Loading and undo restoration rebuild ECS component/entity mappings from stable scene IDs and then restore hierarchy links.
- GLB nodes, skin/morph/animation data, sculpt meshes, Face Sets and multires data retain their existing serialization paths.

Hierarchy links are validated for missing objects, duplicate child assignments, self-parenting and cycles before a version 6 project is committed to the live scene.

## Managed jobs and sculpt compatibility

The central JobSystem accepts CPU-only background jobs and joins workers during engine shutdown. Jobs must not call GLES or directly mutate render-thread-owned data.

The existing sculpt queue/worker remains independent and unchanged. Its bounded queue, back-pressure, stroke ordering and drain behavior are preserved. It has not yet been migrated to JobSystem because safe cancellation/stop/join semantics and real-device sculpt regression coverage are still required.

## Reflection

The registry exposes Vec3, Transform, Color, Material, Camera, Mesh, SceneObject, SceneObjectLinkComponent, TransformComponent, MaterialComponent, MeshResourceHandle, MeshComponent, CameraComponent and HierarchyComponent.

Mesh metrics are read-only reflected properties. The existing Details panel is not yet automatically generated from reflection metadata.

## Verification

Host integration tests cover:
- Entity generation and component storage.
- Transform, Mesh, Material, Camera and Hierarchy reflection.
- ECS-side Transform and Material changes copied back into the existing Scene.
- Legacy Scene changes mirrored into ECS.
- Custom mesh handle resolution against actual Mesh resources.
- Parent/child relation management, cycle rejection and hierarchy snapshot restoration.
- ECS-built renderer scene snapshot.
- CameraComponent-to-native-Camera synchronization.
- EventBus, managed jobs and Engine lifecycle.

GitHub Actions additionally runs Android native compilation and debug APK assembly. Physical-device checks for editor gestures, Play mode, GLB character playback, sculpting, project round trips and Meshy3D export/import remain outstanding.

## Explicit remaining work

1. Make hierarchy transforms propagate correctly to world space and support hierarchy-aware selection/gizmos.
2. Make the ECS the authoritative scene store after editor, runtime, importer, sculpt, undo/redo and save/load parity tests are complete.
3. Replace the compatibility snapshot with direct ECS renderer iteration once render ordering, custom GPU resources and all render passes have proven parity.
4. Add material texture/sampler resource handles and asset database integration.
5. Migrate the sculpt worker only after safe cancellation and lifecycle tests.
