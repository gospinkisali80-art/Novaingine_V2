#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

#include "../ThirdParty/BasisUniversal/transcoder/basisu_transcoder.h"
#include "MaterialTextures.h"

namespace nova { namespace rendering {

// Transcode BasisLZ ETC1S and UASTC KTX2 images to ETC2 RGBA8 blocks.
// ETC2 RGBA8 is mandatory in OpenGL ES 3.0 and carries the alpha plane too.
inline bool decodeBasisKtx2(const std::vector<uint8_t>& bytes,
                            TexturePixels& output,
                            std::string* error = nullptr) {
    auto fail = [&](const char* message) {
        if (error) *error = message;
        output = TexturePixels{};
        return false;
    };
    if (!isKtx2File(bytes) || bytes.size() < 80 ||
        bytes.size() > std::numeric_limits<uint32_t>::max())
        return fail("Invalid or oversized Basis KTX2 input");

    const uint32_t byteCount = static_cast<uint32_t>(bytes.size());
    static std::once_flag initializeFlag;
    std::call_once(initializeFlag, [] { basist::basisu_transcoder_init(); });

    basist::ktx2_transcoder transcoder;
    if (!transcoder.init(bytes.data(), byteCount))
        return fail("Basis Universal rejected the KTX2 container");

    if (transcoder.get_width() == 0 || transcoder.get_height() == 0 ||
        transcoder.get_width() > 8192 || transcoder.get_height() > 8192 ||
        transcoder.get_faces() != 1 || transcoder.get_layers() > 1 ||
        transcoder.get_levels() == 0 || transcoder.get_levels() > 16)
        return fail("Basis KTX2 must be a bounded 2D texture with up to 16 mip levels");

    if (!transcoder.start_transcoding())
        return fail("Basis Universal could not initialize KTX2 transcoding");

    const auto format = basist::transcoder_texture_format::cTFETC2_RGBA;
    TexturePixels decoded;
    decoded.width = static_cast<int>(transcoder.get_width());
    decoded.height = static_cast<int>(transcoder.get_height());
    const bool sourceIsSrgb = transcoder.is_srgb();
    decoded.compressedInternalFormat = sourceIsSrgb
            ? 0x9279u  // GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC
            : 0x9278u; // GL_COMPRESSED_RGBA8_ETC2_EAC
    decoded.sampledLinear = sourceIsSrgb;

    size_t totalBytes = 0;
    decoded.compressedLevels.reserve(transcoder.get_levels());
    for (uint32_t level = 0; level < transcoder.get_levels(); ++level) {
        basist::ktx2_image_level_info info{};
        if (!transcoder.get_image_level_info(info, level, 0, 0))
            return fail("Basis KTX2 mip-level metadata is invalid");
        if (info.m_orig_width == 0 || info.m_orig_height == 0 ||
            info.m_orig_width > 8192 || info.m_orig_height > 8192 ||
            info.m_total_blocks == 0)
            return fail("Basis KTX2 mip dimensions or block count is invalid");

        const uint32_t byteSize =
                basist::basis_compute_transcoded_image_size_in_bytes(
                        format, info.m_orig_width, info.m_orig_height);
        if (byteSize == 0 || byteSize > 16u * 1024u * 1024u ||
            totalBytes + byteSize > 16u * 1024u * 1024u)
            return fail("Basis KTX2 transcoded mip chain exceeds the 16 MiB import limit");

        TextureMipLevel mip;
        mip.width = static_cast<int>(info.m_orig_width);
        mip.height = static_cast<int>(info.m_orig_height);
        mip.bytes.resize(byteSize);
        if (!transcoder.transcode_image_level(
                level, 0, 0, mip.bytes.data(), info.m_total_blocks, format))
            return fail("Basis Universal failed to transcode a KTX2 mip level");

        totalBytes += mip.bytes.size();
        decoded.compressedLevels.push_back(std::move(mip));
    }

    if (!decoded.valid())
        return fail("Basis KTX2 ETC2 output failed texture validation");
    output = std::move(decoded);
    if (error) error->clear();
    return true;
}

} } // namespace nova::rendering
