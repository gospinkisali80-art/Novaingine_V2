# Novaingine V2 — Full Engine Engineering Roadmap

This document is the engineering target for Novaingine V2. It is written for the existing Android-first native engine, not as a plan to replace it with a web app or a desktop engine.

## Product and platform constraints

- Primary platform: Android, ARM64, landscape editor and game viewport.
- Runtime: C++17 native engine through JNI; Java owns Android lifecycle, editor UI and phone input.
- Graphics API: OpenGL ES 3.x on the current path.
- Build: Gradle, Android NDK and CMake.
- Asset interchange: glTF 2.0 / GLB, with Meshy3D as the in-project modelling and asset workspace.
- Keep the existing main-branch arena and its PLAY + MORE entry screen unchanged. All upgrades land on `meshynova-integration-upgrade` until explicitly approved.
- Prioritize reliable interaction and stable frame time over desktop-only rendering features that are not a good fit for the mobile renderer.

## Current source audit

The repository already contains a meaningful native engine foundation:

| System | Present in the source | Remaining gap |
| --- | --- | --- |
| Native engine | C++17, JNI bridge, Android NDK and CMake | Explicit engine lifecycle, subsystem ownership, diagnostics and testable interfaces |
| Renderer | OpenGL ES 3 scene renderer, GGX-style metallic/roughness lighting, directional shadow map, sky, selection rendering and statistics | Texture-backed PBR, image-based lighting, robust material pipeline, quality tiers, batching/instancing and scalable shadow budgets |
| Geometry | Mesh data, primitive builder, modelling operations, BVH/chunked native sculpt mesh | Complete modelling operations, stable topology pipeline and consistent geometry/collision validation |
| Meshy3D sculpting | 25 Java brush kernels, per-vertex falloff and pressure path, mask tools, linear subdivision preparation | Physical-phone interaction validation, brush-specific visual QA on GLB assets and stress tests at realistic mesh sizes |
| Voxel remeshing | Surface voxel remesher that does not fill interior cavities | Mask transfer and topology regression validation after every supported operation |
| GLB import | cgltf parsing, triangle geometry, normals, UV0, PBR base-colour factor, metallic and roughness; scene-node traversal and world-transform baking are being added | Skinning, morph targets, animation clips, texture images/samplers, tangents, multiple UV sets, node animation and robust material/texture binding |
| Physics | Character movement, gravity, jump, static bounds and custom-mesh triangle collision/surface tests | Dynamic rigid bodies, collision shapes, broadphase, continuous collision, constraints, friction/restitution and stable fixed-step simulation |
| Gameplay scripting | Basic BeginPlay/Tick, move, rotate, scale, visibility and branch nodes | Event system, variables, input nodes, timers, components, spawn/destroy, collision events, debugging and persistent script assets |
| Scene | Scene objects, transforms, materials and selection | Component/entity model, parent-child scene graph, prefabs, serialization and runtime/editor separation |
| Animation | glTF parser dependency is present | Joint hierarchy, inverse bind matrices, vertex weights, GPU/CPU skinning, morph deformation, state machines, IK/FK and retargeting |
| Build pipeline | GitHub Actions Android test/build and APK artifact | Reproducible build metadata, regression gates, dependency caching and performance reporting |

A source feature is not considered complete merely because its class or UI control exists. It must be connected to the runtime and have a test that exercises the real operation.

## Architecture principles

### 1. Keep the native runtime authoritative

C++ owns scene simulation, geometry, physics, renderer resources and gameplay execution. Java/JNI exposes narrow commands and frame/input data. Do not create a second shadow copy of gameplay state in the UI.

### 2. Separate editor state from runtime state

The editor may select, transform, hide, inspect or modify assets. Play mode runs a runtime world with its own lifecycle and input routing. Entering or leaving Play must not corrupt the editable scene.

### 3. Build a mobile renderer with explicit quality tiers

Use a scalable forward renderer on the current OpenGL ES path. Support Low, Balanced and High quality profiles, each with defined limits for shadow resolution, texture size, particle count, post-processing and mesh complexity. A future Vulkan backend can be evaluated separately; it must not be required for the baseline Android build.

Do not promise Nanite or Lumen as GLES features. Build mobile-appropriate alternatives such as mesh LOD, frustum culling, static batching, instancing, baked environment lighting and controlled dynamic shadows.

### 4. Treat GLB as a scene and animation format

Import scene nodes and instances, not just mesh arrays. Preserve transforms and hierarchy. Then support materials, texture assets, morph targets, skin joints, inverse bind matrices, vertex weights and animation samplers/channels. Export must round-trip supported data and report unsupported extensions rather than silently dropping important content.

### 5. Make simulation deterministic enough to test

Physics and gameplay use a fixed simulation step with bounded catch-up. Rendering interpolates between simulation states. Pause, resume and lifecycle changes must not create large time steps or duplicate input events.

### 6. Keep every feature measurable

Every feature must have:
- A pure or isolated algorithm test where possible.
- An integration test for the engine/UI bridge.
- A regression test for previous bugs.
- A real-device validation checklist before it is described as phone-tested.

## Implementation sequence and acceptance criteria

### Milestone A — Reliability foundation

- Complete the 25 Meshy3D brush behaviours and ensure each brush has a distinct mathematical operation.
- Keep mask/unmask operations separate from geometry operations.
- Preserve mask weights through voxel remeshing.
- Prevent sculpt gestures from becoming camera gestures.
- Validate extrusion, inset, bevel and remesh topology on closed meshes, open surfaces and imported GLB triangulations.
- Verify object selection, drag, transform gizmos and undo/redo against the same active object.

**Acceptance:** all brush kernels pass automated behaviour tests; mask-only strokes never alter topology; closed extrusion has two incident faces per manifold edge; sculpt edits persist through save, reload and remesh; on-device thumb strokes are reliable.

### Milestone B — GLB asset pipeline

- Traverse selected glTF scenes and node hierarchies, and support repeated mesh instances.
- Correctly transform positions and inverse-transpose normals for node transforms.
- Import PBR factors, images, samplers, UV sets and tangent data.
- Add morph target storage and CPU deformation first, then optimize hot paths.
- Add skin joint/weight import, inverse-bind matrices and skeletal pose evaluation.
- Import animation samplers/channels and implement clip playback, blending and events.
- Preserve names, hierarchy and transforms through export/import.

**Acceptance:** test assets cover node transforms, multiple mesh instances, mirrored/non-uniform transforms, texture maps, morph targets, skins, animation clips and invalid files. Unsupported asset data is reported instead of silently discarded.

### Milestone C — Scene and gameplay architecture

- Introduce entities/components while keeping existing SceneObject content compatible during migration.
- Add parent-child transforms with local/world transform propagation.
- Separate editor world from play world.
- Add prefab/instance data, serialization versioning and resource references.
- Expand the gameplay runtime with events, variables, functions, input, timers, collision events and spawn/destroy operations.
- Add script execution limits, diagnostics and per-node error reporting.

**Acceptance:** a sample scene can be saved, reloaded, duplicated, played, paused and restored without editor-state loss. Script graphs execute deterministically and report broken links and invalid targets.

### Milestone D — Physics

- Add rigid-body component data: mass, linear/angular velocity, damping, gravity scale, kinematic/static state and material coefficients.
- Add collision shapes: sphere, capsule, box and triangle mesh.
- Add broadphase candidate filtering and narrowphase contact generation.
- Add fixed-step integration, restitution, friction, sleeping and continuous collision for fast movers.
- Add constraints and joints only after body/contact stability is measured.
- Connect the character controller to the same collision query layer.

**Acceptance:** automated scenes cover falling/resting bodies, stacking, sliding, bouncing, moving platforms, thin-wall sweeps, concave static meshes and hollow mesh collision. Tests assert bounded penetration and stable frame-to-frame behaviour.

### Milestone E — Rendering and materials

- Build a real material asset system with base colour, normal, metallic/roughness, occlusion and emissive channels.
- Add texture loading, mipmaps, compression-aware asset handling and texture lifetime management.
- Add environment lighting and a consistent tone-mapping/exposure path.
- Add shadow quality tiers and bias controls; avoid per-frame render-target reallocations.
- Add frustum culling, LOD selection, batching/instancing and draw-call budgets.
- Add optional post effects only when they fit the Android device budget.

**Acceptance:** reference scenes are checked at each quality tier. Material/lighting tests cover roughness, metalness, normal maps, alpha modes and texture colour space. GPU memory and frame time are measured on the target Android device.

### Milestone F — Animation and character systems

- Complete skeleton hierarchy, skin weights and actual mesh deformation.
- Add clip sampling, blend trees/state machines and animation events.
- Add FK/IK tools, retargeting and facial/morph animation.
- Add character controller integration and animation-driven movement options.

**Acceptance:** a weighted character GLB plays imported clips, blends states, deforms correctly, can be retargeted to a compatible rig and remains stable under game movement.

### Milestone G — Production editor and deployment

- Asset browser, import settings, resource dependency tracking and reusable prefabs.
- Scene hierarchy, details/inspector, material editor, animation editor and visual scripting editor.
- Audio system with spatial sources, attenuation and bus controls.
- UI/HUD authoring and runtime input actions.
- Profiler for CPU, GPU, draw calls, triangles, memory, physics and script time.
- Build profiles, APK export, versioned project serialization and crash diagnostics.

**Acceptance:** create a small complete game using only Novaingine tools, save the project, build an APK, install it on the target phone, play a full test level and inspect performance without external editor dependencies.

## Build and CI strategy

Use cached dependencies and build outputs where safe; avoid building obsolete commits from the same branch. Run unit/regression tests before packaging. Preserve the failing logs as actionable diagnostics. Keep release APKs tied to an exact commit SHA and build ID.

Incredibuild's useful lesson is task reuse and distributed work scheduling. For this repository, start with Gradle dependency/build caching and branch-level concurrency; only consider distributed C++ compilation if profiling proves native compilation is a meaningful bottleneck.

## External research references

- Incredibuild build acceleration: https://www.incredibuild.com/solutions/build-acceleration
- Gradle GitHub Actions and caching: https://github.com/gradle/actions
- Unreal Engine rendering overview: https://dev.epicgames.com/documentation/en-us/unreal-engine/rendering-overview-in-unreal-engine
- Unreal mobile renderer: https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-mobile-renderer-in-unreal-engine
- Unity render pipelines: https://docs.unity3d.com/Manual/render-pipelines.html
- Official Unreal Engine channel: https://www.youtube.com/@UnrealEngine
- Official Unity channel: https://www.youtube.com/@Unity

RAGE is proprietary. Public information is insufficient to responsibly document its internal source architecture, so this roadmap takes no claims about undocumented RAGE internals. The transferable engineering target is reliability, content scale, streaming, simulation quality and disciplined build tooling—not copying private implementation details.
