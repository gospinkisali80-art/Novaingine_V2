#pragma once

#include <cstddef>
#include <cstdint>

#include "../Camera/Camera.h"
#include <vector>

namespace nova {

struct TexturePixels {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;

    bool valid() const {
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192)
            return false;
        const size_t expected = static_cast<size_t>(width) *
                                static_cast<size_t>(height) * 4u;
        return rgba.size() == expected;
    }
};

struct MaterialTextureSet {
    TexturePixels baseColor;
    TexturePixels normal;
    TexturePixels metallicRoughness;
    TexturePixels emissive;
    Vec3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
};

} // namespace nova
