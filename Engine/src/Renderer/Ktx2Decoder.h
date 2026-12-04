#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "MaterialTextures.h"

namespace nova { namespace rendering {

inline uint32_t ktx2ReadU32(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24u);
}

inline uint64_t ktx2ReadU64(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint64_t>(ktx2ReadU32(bytes, offset)) |
           (static_cast<uint64_t>(ktx2ReadU32(bytes, offset + 4)) << 32u);
}

inline bool isKtx2File(const std::vector<uint8_t>& bytes) {
    static const uint8_t identifier[12] = {
        0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A
    };
    return bytes.size() >= 12 && std::memcmp(bytes.data(), identifier, 12) == 0;
}

// Parses KTX2 files whose level payloads are already GPU block-compressed.
// BasisLZ/UASTC and other supercompressed payloads require a Basis Universal
// transcoder and are intentionally rejected instead of being treated as RGBA.
inline bool decodeKtx2GpuCompressed(const std::vector<uint8_t>& bytes,
                                    TexturePixels& output,
                                    std::string* error = nullptr) {
    auto fail = [&](const char* reason) {
        if (error) *error = reason;
        output = TexturePixels{};
        return false;
    };
    if (!isKtx2File(bytes) || bytes.size() < 104)
        return fail("Invalid or truncated KTX2 header");

    const uint32_t vkFormat = ktx2ReadU32(bytes, 12);
    const uint32_t typeSize = ktx2ReadU32(bytes, 16);
    const uint32_t width = ktx2ReadU32(bytes, 20);
    const uint32_t height = ktx2ReadU32(bytes, 24);
    const uint32_t depth = ktx2ReadU32(bytes, 28);
    const uint32_t layers = ktx2ReadU32(bytes, 32);
    const uint32_t faces = ktx2ReadU32(bytes, 36);
    const uint32_t declaredLevels = ktx2ReadU32(bytes, 40);
    const uint32_t supercompression = ktx2ReadU32(bytes, 44);
    const uint32_t levelCount = std::max(1u, declaredLevels);

    if (width == 0 || height == 0 || width > 8192 || height > 8192 ||
        depth > 1 || layers > 1 || faces != 1 || typeSize == 0 ||
        levelCount > 16) return fail("Only bounded 2D KTX2 textures are supported");
    if (vkFormat == 0 || supercompression != 0)
        return fail("Basis/supercompressed KTX2 needs a Basis Universal transcoder");

    uint32_t glFormat = 0;
    bool sampledLinear = false;
    switch (vkFormat) {
        case 147: glFormat = 0x9274u; break; // ETC2 RGB8 UNORM
        case 148: glFormat = 0x9275u; sampledLinear = true; break;
        case 149: glFormat = 0x9276u; break; // ETC2 RGB8A1 UNORM
        case 150: glFormat = 0x9277u; sampledLinear = true; break;
        case 151: glFormat = 0x9278u; break; // ETC2 RGBA8 UNORM
        case 152: glFormat = 0x9279u; sampledLinear = true; break;
        default:
            // Vulkan ASTC LDR block formats 4x4 through 12x12 map to the
            // contiguous KHR_texture_compression_astc OpenGL enum ranges.
            if (vkFormat >= 157 && vkFormat <= 184) {
                const uint32_t block = (vkFormat - 157u) / 2u;
                sampledLinear = ((vkFormat - 157u) % 2u) == 1u;
                glFormat = (sampledLinear ? 0x93D0u : 0x93B0u) + block;
            } else {
                return fail("KTX2 Vulkan format is not supported by the ETC2/ASTC uploader");
            }
            break;
    }

    if (80u + static_cast<uint64_t>(levelCount) * 24u > bytes.size())
        return fail("KTX2 level index is truncated");

    TexturePixels decoded;
    decoded.width = static_cast<int>(width);
    decoded.height = static_cast<int>(height);
    decoded.compressedInternalFormat = glFormat;
    decoded.sampledLinear = sampledLinear;
    decoded.compressedLevels.reserve(levelCount);
    uint64_t totalBytes = 0;
    int expectedWidth = static_cast<int>(width);
    int expectedHeight = static_cast<int>(height);
    for (uint32_t level = 0; level < levelCount; ++level) {
        const size_t entry = 80u + static_cast<size_t>(level) * 24u;
        const uint64_t byteOffset = ktx2ReadU64(bytes, entry);
        const uint64_t byteLength = ktx2ReadU64(bytes, entry + 8);
        const uint64_t uncompressedLength = ktx2ReadU64(bytes, entry + 16);
        if (byteLength == 0 || byteLength > 16u * 1024u * 1024u ||
            byteOffset > bytes.size() || byteLength > bytes.size() - byteOffset)
            return fail("KTX2 mip payload range is invalid");
        totalBytes += byteLength;
        if (totalBytes > 16u * 1024u * 1024u)
            return fail("KTX2 texture exceeds the 16 MiB import limit");
        if (uncompressedLength != 0 && uncompressedLength < byteLength)
            return fail("KTX2 mip metadata has inconsistent lengths");
        TextureMipLevel mip;
        mip.width = expectedWidth;
        mip.height = expectedHeight;
        mip.bytes.assign(bytes.begin() + static_cast<std::ptrdiff_t>(byteOffset),
                         bytes.begin() + static_cast<std::ptrdiff_t>(byteOffset + byteLength));
        decoded.compressedLevels.push_back(std::move(mip));
        expectedWidth = std::max(1, expectedWidth / 2);
        expectedHeight = std::max(1, expectedHeight / 2);
    }
    if (!decoded.valid()) return fail("KTX2 texture failed compressed mip validation");
    output = std::move(decoded);
    if (error) error->clear();
    return true;
}

} } // namespace nova::rendering
