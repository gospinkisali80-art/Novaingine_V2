#include "SceneFactory.h"
#include <string>

namespace nova {

namespace {

Color makeColor(float r, float g, float b) {
    return Color(r, g, b, 1.0f);
}

// Scene transform scale is the full primitive size. PrimitiveBuilder meshes
// are authored around the origin with local bounds of approximately +/-0.5.
uint32_t addObject(
    Scene& scene,
    const std::string& name,
    PrimitiveType primitive,
    Vec3 position,
    Vec3 scale,
    Color color,
    Vec3 rotation = Vec3(0.0f, 0.0f, 0.0f)
) {
    Transform transform;
    transform.position = position;
    transform.rotation = rotation;
    transform.scale = scale;

    const uint32_t objectId =
        scene.addObject(name, primitive, transform, color);

    SceneObject* object = scene.find(objectId);
    if (object != nullptr) {
        object->material.baseColor =
            Vec3(color.r, color.g, color.b);
        object->material.roughness = 0.72f;
        object->material.metallic = 0.0f;

        if (name.find("Wall") != std::string::npos ||
            name.find("Concrete") != std::string::npos ||
            name.find("Stair") != std::string::npos ||
            name.find("Pedestal Body") != std::string::npos ||
            name.find("Deck") != std::string::npos) {
            object->material.roughness = 0.88f;
        }

        if (name == "Arena Floor") {
            // Polished architectural concrete: broad highlights without
            // making the floor look like a mirror.
            object->material.roughness = 0.34f;
            object->material.metallic = 0.025f;
        }

        if (name.find("Floor Joint") == 0) {
            object->material.roughness = 0.78f;
        }

        if (name.find("Yellow") != std::string::npos ||
            name.find("Gold") != std::string::npos ||
            name.find("Portal") != std::string::npos) {
            object->material.roughness = 0.27f;
            object->material.metallic = 0.12f;
        }

        if (name.find("Trim") != std::string::npos) {
            object->material.roughness = 0.22f;
            object->material.metallic = 0.18f;
        }

        if (name.find("Pedestal Top") != std::string::npos) {
            object->material.roughness = 0.30f;
            object->material.metallic = 0.035f;
        }
    }

    return objectId;
}

void addCube(
    Scene& scene,
    const std::string& name,
    Vec3 position,
    Vec3 size,
    Color color,
    Vec3 rotation = Vec3(0.0f, 0.0f, 0.0f)
) {
    addObject(scene, name, PrimitiveType::Cube,
              position, size, color, rotation);
}

void addRamp(
    Scene& scene,
    const std::string& name,
    float x,
    float z
) {
    // PrimitiveBuilder::createRamp rises toward local +Z. Rotate 180 degrees
    // around Y so its high end meets the raised rear-side platform.
    addObject(scene, name, PrimitiveType::Ramp,
        Vec3(x, 1.50f, z),
        Vec3(6.2f, 3.0f, 7.0f),
        makeColor(0.99f, 0.62f, 0.035f),
        Vec3(0.0f, 180.0f, 0.0f));
}

} // namespace

void SceneFactory::buildDefaultScene(Scene& scene) {
    scene.clear();

    const Color floor = makeColor(0.47f, 0.47f, 0.46f);
    const Color concrete = makeColor(0.43f, 0.44f, 0.45f);
    const Color concreteDark = makeColor(0.34f, 0.35f, 0.36f);
    const Color grout = makeColor(0.22f, 0.23f, 0.24f);
    const Color yellow = makeColor(1.00f, 0.63f, 0.025f);
    const Color gold = makeColor(1.00f, 0.76f, 0.12f);
    const Color pedestalTop = makeColor(0.73f, 0.72f, 0.68f);

    // Large seamless courtyard slab. The renderer supplies fine concrete
    // grain and the authored slab joints below provide readable tile scale.
    addObject(scene, "Arena Floor", PrimitiveType::Cube,
        Vec3(0.0f, -0.18f, 0.0f),
        Vec3(48.0f, 0.36f, 52.0f), floor);

    // Tall side walls. The front is intentionally open so the viewport camera
    // can sit inside the arena and show the floor leading toward the gateway.
    addCube(scene, "West Concrete Wall",
        Vec3(-23.65f, 2.80f, -0.5f),
        Vec3(0.70f, 5.60f, 51.0f), concrete);
    addCube(scene, "East Concrete Wall",
        Vec3(23.65f, 2.80f, -0.5f),
        Vec3(0.70f, 5.60f, 51.0f), concrete);

    // Rear wall is split to create a real open entrance rather than a yellow
    // rectangle floating in front of an uninterrupted wall.
    addCube(scene, "North West Concrete Wall",
        Vec3(-14.65f, 2.80f, -25.35f),
        Vec3(18.00f, 5.60f, 0.70f), concrete);
    addCube(scene, "North East Concrete Wall",
        Vec3(14.65f, 2.80f, -25.35f),
        Vec3(18.00f, 5.60f, 0.70f), concrete);

    // Concrete wall bases and top coping give the arena perimeter depth.
    addCube(scene, "West Wall Base",
        Vec3(-23.20f, 0.34f, -0.5f),
        Vec3(0.24f, 0.68f, 50.8f), concreteDark);
    addCube(scene, "East Wall Base",
        Vec3(23.20f, 0.34f, -0.5f),
        Vec3(0.24f, 0.68f, 50.8f), concreteDark);
    addCube(scene, "West Wall Cap",
        Vec3(-23.65f, 5.66f, -0.5f),
        Vec3(0.92f, 0.22f, 51.0f), concreteDark);
    addCube(scene, "East Wall Cap",
        Vec3(23.65f, 5.66f, -0.5f),
        Vec3(0.92f, 0.22f, 51.0f), concreteDark);

    // New front perimeter wall. Two concrete wings preserve a wide,
    // centered entrance so the editor camera can look through the opening
    // into the full courtyard instead of sitting outside an open-ended slab.
    addCube(scene, "South West Concrete Wall",
        Vec3(-14.65f, 2.80f, 25.35f),
        Vec3(18.00f, 5.60f, 0.70f), concrete);
    addCube(scene, "South East Concrete Wall",
        Vec3(14.65f, 2.80f, 25.35f),
        Vec3(18.00f, 5.60f, 0.70f), concrete);
    addCube(scene, "South West Wall Cap",
        Vec3(-14.65f, 5.66f, 25.35f),
        Vec3(18.00f, 0.22f, 0.92f), concreteDark);
    addCube(scene, "South East Wall Cap",
        Vec3(14.65f, 5.66f, 25.35f),
        Vec3(18.00f, 0.22f, 0.92f), concreteDark);

    // Rectangular yellow portal frame at the back of the arena.
    addCube(scene, "Yellow Portal Left",
        Vec3(-5.55f, 2.72f, -19.72f),
        Vec3(0.82f, 5.25f, 0.90f), yellow);
    addCube(scene, "Yellow Portal Right",
        Vec3(5.55f, 2.72f, -19.72f),
        Vec3(0.82f, 5.25f, 0.90f), yellow);
    addCube(scene, "Yellow Portal Header",
        Vec3(0.0f, 5.30f, -19.72f),
        Vec3(11.90f, 0.82f, 0.90f), yellow);
    addCube(scene, "Portal Inner Gold Trim",
        Vec3(0.0f, 4.75f, -19.18f),
        Vec3(10.55f, 0.12f, 0.10f), gold);

    // Raised rear stage and its long gold edge line.
    addCube(scene, "Rear Raised Deck",
        Vec3(0.0f, 0.48f, -17.35f),
        Vec3(30.0f, 0.96f, 4.80f), concreteDark);
    addCube(scene, "Rear Gold Deck Trim",
        Vec3(0.0f, 0.99f, -14.92f),
        Vec3(29.5f, 0.12f, 0.18f), gold);

    // Wide, evenly spaced center stairs connecting the courtyard to the deck.
    for (int step = 0; step < 4; ++step) {
        const float height = 0.24f * static_cast<float>(step + 1);
        const float z = -11.30f - 1.15f * static_cast<float>(step);
        addCube(scene, "Center Stair " + std::to_string(step + 1),
            Vec3(0.0f, height * 0.5f, z),
            Vec3(6.40f, height, 1.20f), concrete);
        addCube(scene, "Center Stair Gold Nosing " + std::to_string(step + 1),
            Vec3(0.0f, height + 0.012f, z + 0.57f),
            Vec3(6.40f, 0.035f, 0.08f), gold);
    }

    // Matching left/right ramps and raised landing platforms.
    addRamp(scene, "Yellow Left Ramp", -11.35f, -5.75f);
    addRamp(scene, "Yellow Right Ramp", 11.35f, -5.75f);
    addCube(scene, "Yellow Left Ramp Landing",
        Vec3(-11.35f, 2.82f, -10.15f),
        Vec3(6.70f, 0.38f, 2.35f), yellow);
    addCube(scene, "Yellow Right Ramp Landing",
        Vec3(11.35f, 2.82f, -10.15f),
        Vec3(6.70f, 0.38f, 2.35f), yellow);

    // Central circular pedestal: dark concrete body, gold perimeter ring,
    // and a lighter stone top surface.
    addObject(scene, "Central Pedestal Body", PrimitiveType::Cylinder,
        Vec3(0.0f, 0.53f, 0.15f),
        Vec3(9.20f, 1.20f, 9.20f), concreteDark);
    addObject(scene, "Central Pedestal Gold Trim", PrimitiveType::Cylinder,
        Vec3(0.0f, 1.18f, 0.15f),
        Vec3(9.42f, 0.22f, 9.42f), gold);
    addObject(scene, "Central Pedestal Top", PrimitiveType::Cylinder,
        Vec3(0.0f, 1.32f, 0.15f),
        Vec3(8.98f, 0.16f, 8.98f), pedestalTop);

    // Rear ledge blocks and small test props, intentionally arranged in a
    // balanced composition around the portal and paired ramps.
    addCube(scene, "Yellow Rear Block Left",
        Vec3(-14.00f, 1.80f, -14.10f),
        Vec3(2.20f, 1.80f, 2.20f), yellow);
    addCube(scene, "Yellow Rear Block Right",
        Vec3(14.00f, 1.80f, -14.10f),
        Vec3(2.20f, 1.80f, 2.20f), yellow);
    addCube(scene, "Yellow Portal Side Block Left",
        Vec3(-7.45f, 0.78f, -13.20f),
        Vec3(1.80f, 1.56f, 1.80f), gold);
    addCube(scene, "Yellow Portal Side Block Right",
        Vec3(7.45f, 0.78f, -13.20f),
        Vec3(1.80f, 1.56f, 1.80f), gold);

    addCube(scene, "Yellow Courtyard Block Left",
        Vec3(-7.25f, 0.62f, 3.60f),
        Vec3(1.80f, 1.24f, 1.80f), yellow);
    addCube(scene, "Yellow Courtyard Block Right",
        Vec3(7.25f, 0.62f, 3.60f),
        Vec3(1.80f, 1.24f, 1.80f), yellow);

    // Foreground actor sized for normal selection, move, rotate and scale tests.
    const uint32_t heroCube = addObject(scene, "Hero Selection Cube",
        PrimitiveType::Cube,
        Vec3(7.60f, 1.05f, 9.20f),
        Vec3(2.10f, 2.10f, 2.10f), yellow);
    addCube(scene, "Blue Reference Cube",
        Vec3(-7.60f, 0.70f, 9.20f),
        Vec3(1.40f, 1.40f, 1.40f),
        makeColor(0.10f, 0.30f, 0.62f));

    // True floor joints at architectural slab intervals. The editor grid stays
    // disabled; these are part of the arena's own concrete floor construction.
    for (int i = -4; i <= 4; ++i) {
        const float offset = static_cast<float>(i) * 4.50f;
        addCube(scene, "Floor Joint X " + std::to_string(i + 4),
            Vec3(offset, 0.008f, 0.0f),
            Vec3(0.025f, 0.018f, 51.6f), grout);
        addCube(scene, "Floor Joint Z " + std::to_string(i + 4),
            Vec3(0.0f, 0.008f, offset),
            Vec3(47.6f, 0.018f, 0.025f), grout);
    }

    // A deliberate active test object makes the orange editor outline visible
    // on entry; the Android move gizmo still follows the tap-to-reveal rule.
    scene.select(heroCube);
}

} // namespace nova
