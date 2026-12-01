# Meshy3D + Novaingine Massive Build

## Objective

Develop the existing native Android project into a capable mobile 3D modelling workspace (Meshy3D) and a connected real-time game editor (Novaingine). Preserve existing projects, the large viewport grid, the current sculpt workspace, and the C++17/JNI/OpenGL ES architecture.

This is a staged engineering programme. A feature is complete only after implementation, build validation, and device-level interaction testing. UI labels without working native behavior do not count.

## Reference study

The modelling workflow follows Blender's documented distinction between vertex, edge, and face selection and its topology operators. Blender's toolbar documents Extrude Region, Inset Faces, Bevel, Loop Cut, Knife, Bisect, Poly Build, and related tools:
- https://docs.blender.org/manual/en/latest/modeling/meshes/tools/toolbar.html
- https://docs.blender.org/manual/en/dev/modeling/meshes/editing/index.html

Tutorial references used to understand the actual interaction sequence:
- Joey Carlino, Modeling in Blender for complete beginners (Edit Mode, vertex/edge/face selection, Extrude, Bevel, Inset, Loop Cut, Knife, topology, modifiers): https://www.youtube.com/watch?v=8VmXzjgWQEg
- Ryan King Art, 3D Modeling for Beginners (multi-object editing, component selection, transform axes, selection tools, topology operations): https://www.youtube.com/watch?v=SAcHh9_ZG6A

These references are workflow guidance, not code to copy. The implementation must be native to this project and sized for Android hardware.

## Existing implementation constraints found during audit

- The active sculpt editor is ManualSculptWorkspace; it is not a modelling workspace.
- nativePickMeshComponent currently rejects input while gSculptMode is true. It can ray-pick only the selected custom mesh outside sculpt mode.
- The current picker returns one component ID. Vertex picking chooses a triangle corner; edge IDs are triangle-local (face * 3 + localEdge), not unique topological edges. These IDs are not yet suitable for reliable multi-selection or robust edge operations.
- MeshModeling::extrudeFace, insetFace, and bevelEdge operate on triangle indices and currently duplicate or split triangle geometry. They are not equivalent to Blender's polygon-region operations on shared manifold topology.
- nativeModelSelectedMesh edits gCustomMeshes, while active sculpt geometry is held separately in gSculptMesh. A guard currently blocks editing the active sculpt mesh to avoid render/CPU mesh divergence. Do not remove this guard until a safe topology synchronization/rebuild path exists.
- Renderer object-outline selection is not the same as per-vertex, per-edge, or per-face component highlighting. Component overlays need their own renderer path and must respect depth testing and camera transforms.

## Nine implementation systems

### 1. Mesh editing and topology
- Dedicated modelling mode separate from sculpt mode.
- Vertex / Edge / Face selection, box/lasso selection, additive and subtractive multi-selection.
- Stable topological IDs based on shared vertices and canonical undirected edges.
- Per-component selected-state rendering.
- Correct region Extrude, Face Inset, Edge/Vertex Bevel, Loop Cut, Knife, Bridge, Fill, Dissolve, Merge, Separate, and Subdivide.
- Selection remapping after topology changes; operations must not use stale IDs.
- Numeric transform fields and Move / Rotate / Scale gizmos.
- Undo/redo snapshots for topology edits.

### 2. Sculpting
- Preserve the existing 25-brush native system.
- Validate each brush against the active mesh and implement thumb-driven stroke sampling, brush radius/strength/hardness, pressure, symmetry, masking, and stable normals.
- Synchronize CPU mesh, GPU chunks, BVH, adjacency, masks, and saved project data after refinement and topology changes.
- Add sculpt undo/redo without losing the existing scene undo history.

### 3. Complex asset modelling
- Multi-object workflow for vehicles and other multipart assets.
- Object naming, grouping, parenting, duplicate, join, separate, and component organisation.
- Reusable primitives and mesh-part construction.
- Import/export pipeline with validated supported formats; retain materials and object hierarchy where the format permits.

### 4. Materials, UVs, and textures
- UV coordinates and unwrap operations.
- Material slots and per-face material assignment.
- Base color, metallic, roughness, normal maps, texture loading, and texture painting.
- Material preview that matches the runtime renderer as closely as possible.

### 5. Animation
- Timeline, keyframes, interpolation, playback, and transform tracks.
- Skeletal data model and armature/skin support as a later substage.
- Import/export animation only where format support is validated.

### 6. Scene and world building
- Terrain editing, foliage placement, environment controls, lighting, shadows, and scene organisation.
- Preserve the existing large grid and project-start workflow.
- Add camera bookmarks and editor navigation improvements.

### 7. Runtime gameplay systems
- Collision geometry that respects open mesh boundaries and holes.
- Physics bodies, triggers, player controller, mobile touch controls, and camera control.
- Audio sources and navigation as separately testable subsystems.
- Runtime/editor state separation so Play does not corrupt edit data.

### 8. Visual scripting and AI
- Typed visual graph with validated node connections, execution order, variables, events, and actions.
- Save/load graph data with the project.
- AI assistant should generate editable project data through validated engine operations, not merely describe changes or produce decorative primitives.
- Keep the intended Groq + Qwen provider configurable; never embed API secrets in the APK or repository.

### 9. Reliability, performance, and release
- Reproduce and fix flickering, mesh instability, crashes, and dropped sculpt work.
- Bound memory and topology growth for Android devices.
- Add regression checks for save/load, workspace switching, selection, topology edits, sculpt strokes, and Play mode.
- Run Gradle/NDK CI builds and test on the target Android device before calling a release complete.

## Delivery gates

1. Modelling foundation: dedicated mode, stable component indexing, selection state, depth-correct component highlights, and multi-selection.
2. Topology operations: region-based Extrude/Inset/Bevel plus selection remapping and undo.
3. Sculpt integration: safe transitions between modelling and sculpting, with a single authoritative mesh representation.
4. Asset pipeline: multipart assets, materials, UVs, and import/export.
5. Animation and world systems: timeline, terrain, foliage, lighting, and physics.
6. Runtime and scripting: mobile gameplay, visual scripting, AI-assisted editing.
7. Release hardening: regression suite, CI build, device validation, and APK.

## Acceptance rules

- No placeholder controls or fake operations.
- No topology operation on the active sculpt mesh until the authoritative mesh synchronization path is implemented.
- No multi-selection operation by replaying changing triangle indices after each topology edit; use a batch operation or stable component remapping.
- Preserve user scenes and existing project files.
- Report exactly what is implemented, what builds, and what has been tested.