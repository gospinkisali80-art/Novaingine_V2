#include "SceneFactory.h"
#include <string>

namespace nova {

namespace {

Color makeColor(float r, float g, float b) {
    return Color(r, g, b, 1.0f);
}

void addObject(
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
        object->material.roughness = 0.6f;
        object->material.metallic = 0.0f;

        if (name.find("Yellow") != std::string::npos ||
            name.find("Platform") != std::string::npos) {
            object->material.roughness = 0.45f;
        }

        if (name == "Arena Floor") {
            object->material.roughness = 0.85f;
        }

        if (name.find("Wall") != std::string::npos) {
            object->material.roughness = 0.9f;
        }
    }
}

void addMannequin(Scene& scene, Vec3 origin, const std::string& prefix) {
    Color body = makeColor(0.42f, 0.44f, 0.47f);
    Color head = makeColor(0.58f, 0.59f, 0.61f);
    Color joints = makeColor(0.34f, 0.36f, 0.39f);

    addObject(scene, prefix + " Torso", PrimitiveType::Cube,
        {origin.x, origin.y + 1.05f, origin.z},
        {0.48f, 0.72f, 0.25f}, body);

    addObject(scene, prefix + " Head", PrimitiveType::Sphere,
        {origin.x, origin.y + 1.68f, origin.z},
        {0.25f, 0.28f, 0.25f}, head);

    addObject(scene, prefix + " Left Arm", PrimitiveType::Cylinder,
        {origin.x - 0.34f, origin.y + 1.08f, origin.z},
        {0.12f, 0.48f, 0.12f}, body,
        {0.0f, 0.0f, -12.0f});

    addObject(scene, prefix + " Right Arm", PrimitiveType::Cylinder,
        {origin.x + 0.34f, origin.y + 1.08f, origin.z},
        {0.12f, 0.48f, 0.12f}, body,
        {0.0f, 0.0f, 12.0f});

    addObject(scene, prefix + " Left Leg", PrimitiveType::Cylinder,
        {origin.x - 0.14f, origin.y + 0.38f, origin.z},
        {0.14f, 0.42f, 0.14f}, joints);

    addObject(scene, prefix + " Right Leg", PrimitiveType::Cylinder,
        {origin.x + 0.14f, origin.y + 0.38f, origin.z},
        {0.14f, 0.42f, 0.14f}, joints);
}

}

void SceneFactory::buildDefaultScene(Scene& scene) {
    scene.clear();

    const Color concrete = makeColor(0.31f, 0.33f, 0.36f);
    const Color wallColor = makeColor(0.43f, 0.46f, 0.50f);
    const Color tileJoint = makeColor(0.24f, 0.26f, 0.29f);
    const Color yellow = makeColor(0.98f, 0.63f, 0.055f);
    const Color gold = makeColor(0.98f, 0.77f, 0.12f);
    const Color blue = makeColor(0.12f, 0.34f, 0.62f);
    const Color dark = makeColor(0.10f, 0.13f, 0.17f);
    const Color light = makeColor(0.68f, 0.71f, 0.75f);

    // Concrete test arena and raised perimeter walls.
    addObject(scene, "Arena Floor", PrimitiveType::Cube,
        {0.0f, -0.28f, 0.0f}, {16.0f, 0.28f, 16.0f}, concrete);
    addObject(scene, "North Wall", PrimitiveType::Cube,
        {0.0f, 1.35f, -15.7f}, {16.0f, 1.35f, 0.30f}, wallColor);
    addObject(scene, "South Wall", PrimitiveType::Cube,
        {0.0f, 1.35f, 15.7f}, {16.0f, 1.35f, 0.30f}, wallColor);
    addObject(scene, "West Wall", PrimitiveType::Cube,
        {-15.7f, 1.35f, 0.0f}, {0.30f, 1.35f, 16.0f}, wallColor);
    addObject(scene, "East Wall", PrimitiveType::Cube,
        {15.7f, 1.35f, 0.0f}, {0.30f, 1.35f, 16.0f}, wallColor);

    // Subtle concrete slab joints are part of the example environment, not the editor grid.
    for (int i = -2; i <= 2; ++i) {
        const float offset = static_cast<float>(i) * 5.0f;
        addObject(scene, "Floor Joint X " + std::to_string(i + 3),
            PrimitiveType::Cube, {0.0f, 0.008f, offset},
            {15.7f, 0.008f, 0.018f}, tileJoint);
        addObject(scene, "Floor Joint Z " + std::to_string(i + 3),
            PrimitiveType::Cube, {offset, 0.008f, 0.0f},
            {0.018f, 0.008f, 15.7f}, tileJoint);
    }

    // Central presentation plinth and circular pedestal.
    addObject(scene, "Central Yellow Platform", PrimitiveType::Cube,
        {0.0f, 0.36f, 0.0f}, {3.3f, 0.36f, 3.3f}, yellow);
    addObject(scene, "Central Round Pedestal", PrimitiveType::Cylinder,
        {0.0f, 0.94f, 0.0f}, {1.85f, 0.20f, 1.85f}, gold);

    // Yellow modular obstacles for testing scale, collision, lighting and shadows.
    addObject(scene, "Yellow Block A", PrimitiveType::Cube,
        {-7.0f, 0.80f, -6.0f}, {1.45f, 0.80f, 1.45f}, yellow);
    addObject(scene, "Yellow Block B", PrimitiveType::Cube,
        {7.0f, 0.55f, -6.0f}, {1.15f, 0.55f, 1.15f}, gold);
    addObject(scene, "Yellow Cylinder", PrimitiveType::Cylinder,
        {-7.0f, 0.90f, 6.0f}, {0.90f, 0.90f, 0.90f}, gold);
    addObject(scene, "Yellow Sphere", PrimitiveType::Sphere,
        {7.0f, 1.05f, 6.0f}, {1.05f, 1.05f, 1.05f}, yellow);
    addObject(scene, "Yellow Ramp", PrimitiveType::Ramp,
        {-3.8f, 0.70f, -8.5f}, {2.2f, 0.70f, 1.6f}, yellow);
    addObject(scene, "Yellow Wedge", PrimitiveType::Wedge,
        {4.0f, 0.72f, 8.0f}, {1.8f, 0.72f, 1.8f}, gold,
        {0.0f, 24.0f, 0.0f});

    // Raised steps, beam and contrasting reference shapes.
    addObject(scene, "Platform Step 1", PrimitiveType::Cube,
        {-10.0f, 0.20f, 0.0f}, {1.6f, 0.20f, 2.2f}, yellow);
    addObject(scene, "Platform Step 2", PrimitiveType::Cube,
        {-10.0f, 0.55f, 0.0f}, {1.2f, 0.35f, 1.7f}, gold);
    addObject(scene, "Blue Reference Cube", PrimitiveType::Cube,
        {0.0f, 1.10f, -10.0f}, {0.75f, 0.75f, 0.75f}, blue);
    addObject(scene, "Concrete Reference Sphere", PrimitiveType::Sphere,
        {10.0f, 0.85f, 0.0f}, {0.85f, 0.85f, 0.85f}, light);
    addObject(scene, "Dark Reference Cylinder", PrimitiveType::Cylinder,
        {0.0f, 0.90f, 10.0f}, {0.75f, 0.90f, 0.75f}, dark);

    // Four corner posts make the arena scale and boundary easy to read.
    addObject(scene, "Yellow Corner Post NW", PrimitiveType::Cube,
        {-13.7f, 1.5f, -13.7f}, {0.35f, 1.5f, 0.35f}, yellow);
    addObject(scene, "Yellow Corner Post NE", PrimitiveType::Cube,
        {13.7f, 1.5f, -13.7f}, {0.35f, 1.5f, 0.35f}, yellow);
    addObject(scene, "Yellow Corner Post SW", PrimitiveType::Cube,
        {-13.7f, 1.5f, 13.7f}, {0.35f, 1.5f, 0.35f}, yellow);
    addObject(scene, "Yellow Corner Post SE", PrimitiveType::Cube,
        {13.7f, 1.5f, 13.7f}, {0.35f, 1.5f, 0.35f}, yellow);

    addMannequin(scene, {10.0f, 0.0f, -10.0f}, "Arena Mannequin");

    // The example opens as a clean, unselected scene so the arena is unobstructed.
    scene.deselect();
}

}
