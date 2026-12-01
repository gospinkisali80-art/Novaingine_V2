# Meshy3D + Novaingine V2: nine-workstream build plan

This document is the engineering scope for the requested large upgrade. It separates current code from future work so a menu item or roadmap entry is never mistaken for a finished feature.

## Architecture rules

1. **Edit Mode and Sculpt Mode are separate.** Mesh editing runs on the stored editable mesh. Sculpting remains owned by the CPU-side SculptMesh pipeline. Topology edits are rejected on the active sculpt-authoritative mesh until a safe synchronization/rebuild path exists.
2. **Native geometry is authoritative.** Component picking, selected component IDs, topology edits and render highlights use the same mesh and native selection state. Java owns the controls and status text, not a second copy of mesh topology.
3. **GL work stays on the GL thread.** Java-to-native modelling calls are queued through EngineSurface.
4. **Project data is preserved.** The existing .nova format writes custom mesh vertices, triangle indices and masks. Mesh edits must participate in the custom-mesh undo snapshot.
5. **Mobile performance is a constraint.** Heavy mesh work must be bounded, and selection rendering must remain depth-tested.

## Unified Creator integration milestone

Meshy3D and Novaingine now operate on the same live native scene inside one Activity and one `EngineSurface`; they do not maintain parallel object copies. The shared scene object ID is the selection/handoff identity, and the existing `.nova` project serializer remains the editable source of truth.

The Meshy3D workspace now adds a scene-object picker that selects objects from that shared scene and prepares supported objects as editable meshes. Its `DRAG ON` placement mode sends touch coordinates through `EngineSurface.queueEvent` to native code. The selected object is translated on a camera-facing plane through its starting position, so the user can drag it around the viewport without changing its depth relative to the current view. Drag start creates one scene undo snapshot; move samples do not flood the undo stack. Switching back with `NOVA` returns to the same scene, not a duplicate or an export/import copy.

Play Mode now syncs completed sculpt-worker edits into the retained mesh before taking a native editor snapshot of scene objects, custom mesh data, sculpt masks, selection, camera, physics state and visual-script start state. Visual scripts execute only while Play Mode is active. The editor autosave loop skips runtime, and native project serialization refuses writes while Play Mode is active, preventing temporary gameplay changes from overwriting the authored `.nova` project. Stop restores the captured editor snapshot and camera. These safeguards are implemented in code but still require Android build and on-device verification.

The next seven integration phases are tracked separately:

1. Shared project/session and stable object identity — existing native scene and `.nova` persistence are reused; formal asset GUIDs and project database migration are future work.
2. Meshy3D-to-Novaingine placement and live handoff — shared object picker and touch-drag placement are implemented; device testing remains.
3. Unified asset browser/import/export — Meshy3D now exposes GLB import into the shared scene, shared `.nova` project save, native selected-mesh OBJ export and the shared scene object picker. Asset thumbnails, persistent asset metadata, texture bundles and GLB export remain future work.
4. Complete modelling and sculpt authoring — polygon-aware topology, reliable transform gizmos, safe sculpt/topology synchronization, UVs and modifier stack.
5. Animation and character assembly — skeletons, skinning, keyframes, clips and multi-part character assemblies.
6. Game-world authoring — physics/collision authoring, gameplay components, visual scripting, audio and navigation.
7. Play Mode and release safety — runtime/editor state isolation, save/reopen regression, device profiling and APK validation.

These are seven staged phases. The current implementation includes the shared-scene foundation, first drag-placement workflow and Play Mode editor snapshot/restore slice. The remaining asset pipeline, advanced mesh/sculpt authoring, animation/character tools and expanded game systems are not marked complete.

## Workstreams

| # | Workstream | Current implementation status |
|---|---|---|
| 1 | Modelling workspace | Native primitive-to-mesh conversion, vertex/edge/face picking, planar face-region selection, native multi-select, depth-tested component highlights, batched face extrusion/inset, multi-edge bevel and selected-component Move/Rotate/Scale are implemented. Android Java/NDK CI build succeeded for commit `9d20708ab006a851d80da109046cafc901147e76`. Target-device interaction and topology stress tests remain. |
| 2 | Sculpting | Existing SculptMesh worker, brush settings and manual sculpt workspace are retained. Sculpt topology changes are deliberately protected until synchronization with the stored/render mesh is implemented. Dynamic topology and voxel remeshing are future work. |
| 3 | Complex assets and vehicles | Not implemented as a complete workflow. Planned as multi-part editable assemblies, with separate body, wheel, door, glass, light and interior meshes, plus reliable import/export. |
| 4 | Materials, UVs and textures | Selected-object PBR base-colour, roughness and metallic editing is connected to native renderer uniforms, scene undo and `.nova` serialization. UV editing, unwrap, texture painting, normal maps, texture assets and material slots remain future work. |
| 5 | Animation | The project has scene/visual-script foundations, but a complete keyframe timeline, rigging, skinning and animation editor are not implemented. |
| 6 | Game-engine systems | Existing native scene rendering, camera, shadows, environment controls, physics, terrain and foliage systems are retained. Production GI, reflections, audio, navigation and gameplay authoring need separate implementation and profiling. |
| 7 | AI assistant | The Android AI editor assistant and remote-provider direction are retained. A full end-to-end AI asset pipeline still needs live API configuration, failure handling and tests against real multi-part output. |
| 8 | Stability and project safety | Existing sculpt queue accounting, topology guards and .nova mesh persistence are retained. Regression, stress and device tests are still required before release. |
| 9 | Build and validation | Android Gradle/NDK CI built and uploaded a debug APK for commit `9d20708ab006a851d80da109046cafc901147e76` before the current drag-placement and Play Mode snapshot/restore changes. A fresh build for the latest integration commits and target-device validation remain unconfirmed. |

## Modelling milestone: current scope and limits

The modelling implementation supports a **triangulated mesh** representation. The selected-component overlay is submitted as world-space lines and rendered inside the scene framebuffer with depth testing, so hidden components stay occluded:

- Component modes: Vertex, Edge and Face.
- Face picking groups connected coplanar triangles into one selectable planar face region, so triangulated quads can be selected/extruded/inset as a single region. Vertex and edge picking reject taps too far from the component to avoid arbitrary corner/edge selection. The persistent mesh format is still triangles, not Blender-style polygon/N-gon records.
- Edge IDs use one stable, unique undirected-edge ordering shared by picking and bevel.
- Multi-selection is stored natively and can add/remove components by tapping in Multi mode. Component highlight lines are cached and refreshed only when selection, mesh geometry or object transforms change; coplanar face adjacency is built once for each multi-region operation.
- Selection highlights are drawn by the renderer's existing depth-tested component-line path.
- Face picking resolves connected coplanar triangles to a stable region representative. Face Extrude works on that selected planar region and creates walls only around the region boundary. Inset now uses connected-region topology rather than independently insetting adjacent triangles.
- Inset now groups edge-connected selected triangles into regions, moves shared vertices consistently, and emits walls only along each selected region boundary. It still operates on triangles because the mesh format does not retain polygon/N-gon records; polygon-aware face grouping and exact Blender-style inset offsets remain future work.
- Selected-component Move, Rotate and Scale operate on the selected component vertices around a computed selection centroid, with numeric X/Y/Z axis constraints. A draggable Blender-style transform gizmo and orientation modes remain future work.
- Bevel currently splits triangles around selected unique edges. It is not yet a production bevel with configurable segments, profiles, miter limits or corner patch solving.
- The modelling workspace includes a native PBR material editor for per-object base colour, roughness and metallic. Values are stored on the existing scene material, participate in Undo and are serialized in the existing `.nova` project format.
- The active SculptMesh cannot be edited in this workspace until the two mesh representations can be synchronized safely.

These limitations are intentional and visible in the workspace. They must not be described as full Blender parity.

## Validation checklist

Before merging the modelling milestone:

- [x] Android Java compilation succeeds in GitHub Actions for the previously recorded modelling commit.
- [x] C++ NDK compilation and debug APK packaging succeed in GitHub Actions for the previously recorded modelling commit.
- [ ] Fresh GitHub Actions Java/NDK build succeeds with the unified drag-placement and Play Mode snapshot/restore changes.
- [ ] Install and exercise the APK on the target Android device.
- [ ] Open a project and select a regular scene primitive.
- [ ] Enter Meshy3D Modelling and confirm the primitive converts without changing its transform.
- [ ] Vertex, Edge and Face picking return stable component IDs.
- [ ] Multi mode toggles multiple components and the highlights match selection.
- [ ] Move, rotate and scale selected components along each local axis; undo each transform.
- [ ] Edit selected-object base colour, roughness and metallic; undo and save/reopen the project to verify persistence.
- [ ] Extrude a single triangle and a connected two-triangle region.
- [ ] Inset a selected triangle and multiple triangles.
- [ ] Bevel one edge and multiple edges.
- [ ] Undo/redo each topology operation.
- [ ] Import a GLB from the Meshy3D toolbar and confirm its mesh parts appear in the shared Novaingine scene list.
- [ ] Export the selected editable mesh as OBJ and open the file in a compatible 3D editor.
- [ ] Save, close and reopen the `.nova` project; check edited mesh data and imported parts.
- [ ] Enter Play Mode, move objects/change runtime state, press Stop, and verify editor objects, mesh data and camera are restored.
- [ ] Confirm autosave and direct project-save paths do not write runtime state while Play Mode is active.
- [ ] Confirm visual scripts do not execute in Edit Mode and start correctly in Play Mode.
- [ ] Enter Play Mode from a sculpted project and confirm the most recent completed brush stroke survives Stop.
- [ ] Exit Edit Mode, enter Sculpt Mode and confirm the active sculpt mesh is protected.
- [ ] Test repeated mode switching and scene load/reset to detect stale highlights or crashes.
- [ ] Install and exercise the APK on the target Android device.

## Public references reviewed

These are public learning and technical references used to inform the workflow. No direct review or endorsement was requested from or obtained from Blender or YouTube.

- Blender Manual — [Editing Mesh Objects](https://docs.blender.org/manual/en/latest/modeling/meshes/editing/index.html)
- Blender Manual — [Sculpt Brushes](https://docs.blender.org/manual/en/latest/sculpt_paint/sculpting/brushes/index.html)
- Blender Manual — [Brush behavior and settings](https://docs.blender.org/manual/en/latest/sculpt_paint/sculpting/introduction/brush.html)
- Blender Manual — [Inset Faces](https://docs.blender.org/manual/en/latest/modeling/meshes/editing/face/inset_faces.html)
- Blender Manual — [Material Properties](https://docs.blender.org/manual/en/latest/render/materials/index.html)
- Blender Studio — [Basic Sculpting](https://studio.blender.org/training/blender-fundamentals-45-lts/basic-sculpting/)
- Blender Manual — [Adaptive Resolution](https://docs.blender.org/manual/en/5.3/sculpt_paint/sculpting/introduction/adaptive.html)
- YouTube — [Modeling in Blender for Complete Beginners, Joey Carlino](https://www.youtube.com/watch?v=8VmXzjgWQEg)
- YouTube — [An Introduction to Sculpting Workflows in Blender, Rogi's Tutorials](https://www.youtube.com/watch?v=pLJ1aD8HbNY)
- Android Developers — [GLSurfaceView queueEvent](https://developer.android.com/reference/android/opengl/GLSurfaceView#queueEvent(java.lang.Runnable))
- Android Developers — [Build an OpenGL ES environment](https://developer.android.com/develop/ui/views/graphics/opengl/environment)
- Android NDK — [JNI tips](https://developer.android.com/ndk/guides/jni-tips)
- Khronos Group — [OpenGL ES 3.0 specification](https://registry.khronos.org/OpenGL/specs/es/3.0/)

## Release rule

A workstream is only complete when its implementation, build, save/load behavior and device interaction have been verified. A roadmap item, visible control or successful GitHub commit alone does not satisfy that rule.
