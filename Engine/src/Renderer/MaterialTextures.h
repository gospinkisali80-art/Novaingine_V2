#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "../Camera/Camera.h"

namespace nova {

struct TextureMipLevel {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bytes;
};

struct TextureSamplerSettings {
    // Values match the glTF/OpenGL sampler enumerants.
    int magFilter = 9729;             // LINEAR
    int minFilter = 9987;             // LINEAR_MIPMAP_LINEAR
    int wrapS = 10497;                // REPEAT
    int wrapT = 10497;                // REPEAT
};

struct TextureCoordinateSettings {
    int texCoord = 0;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotation = 0.0f;
};

struct TexturePixels {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
    // Non-zero OpenGL compressed internal format means mip levels contain
    // GPU-ready block-compressed payloads instead of RGBA pixels.
    uint32_t compressedInternalFormat = 0;
    bool sampledLinear = false;
    std::vector<TextureMipLevel> compressedLevels;

    bool valid() const {
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return false;
        if (compressedInternalFormat != 0) {
            if (compressedLevels.empty() || compressedLevels.size() > 16) return false;
            int expectedWidth = width, expectedHeight = height;
            for (const TextureMipLevel& level : compressedLevels) {
                if (level.width != expectedWidth || level.height != expectedHeight ||
                    level.bytes.empty()) return false;
                expectedWidth = expectedWidth > 1 ? expectedWidth / 2 : 1;
                expectedHeight = expectedHeight > 1 ? expectedHeight / 2 : 1;
            }
            return rgba.empty();
        }
        const size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
        return rgba.size() == expected;
    }

    size_t byteSize() const {
        if (compressedInternalFormat != 0) {
            size_t total = 0;
            for (const auto& level : compressedLevels) total += level.bytes.size();
            return total;
        }
        return rgba.size();
    }
};

struct MaterialTextureSet {
    TexturePixels baseColor;
    TexturePixels normal;
    TexturePixels metallicRoughness;
    TexturePixels emissive;
    TextureSamplerSettings baseColorSampler, normalSampler, metallicRoughnessSampler, emissiveSampler;
    TextureCoordinateSettings baseColorCoordinates, normalCoordinates,
                              metallicRoughnessCoordinates, emissiveCoordinates;
    Vec3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
};

} // namespace nova
