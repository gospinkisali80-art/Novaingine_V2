#include <cassert>
#include <cstdint>
#include <string>
#include <vector>
#include "../src/Renderer/Ktx2Decoder.h"

static void write32(std::vector<uint8_t>& out,size_t at,uint32_t value) {
    out[at]=static_cast<uint8_t>(value&255u);
    out[at+1]=static_cast<uint8_t>((value>>8u)&255u);
    out[at+2]=static_cast<uint8_t>((value>>16u)&255u);
    out[at+3]=static_cast<uint8_t>((value>>24u)&255u);
}
static void write64(std::vector<uint8_t>& out,size_t at,uint64_t value) {
    write32(out,at,static_cast<uint32_t>(value));
    write32(out,at+4,static_cast<uint32_t>(value>>32u));
}
static std::vector<uint8_t> makeKtx(uint32_t vkFormat,uint32_t supercompression,
                                    size_t blockBytes) {
    static const uint8_t id[12]={0xAB,0x4B,0x54,0x58,0x20,0x32,0x30,0xBB,0x0D,0x0A,0x1A,0x0A};
    std::vector<uint8_t> bytes(104+blockBytes,0);
    for(size_t i=0;i<12;i++)bytes[i]=id[i];
    write32(bytes,12,vkFormat);write32(bytes,16,1);
    write32(bytes,20,4);write32(bytes,24,4);
    write32(bytes,28,0);write32(bytes,32,0);write32(bytes,36,1);
    write32(bytes,40,1);write32(bytes,44,supercompression);
    write64(bytes,80,104);write64(bytes,88,blockBytes);write64(bytes,96,blockBytes);
    for(size_t i=104;i<bytes.size();i++)bytes[i]=static_cast<uint8_t>(i&255u);
    return bytes;
}
int main() {
    using namespace nova;
    TexturePixels etc;
    std::string error;
    assert(rendering::decodeKtx2GpuCompressed(makeKtx(147,0,8),etc,&error));
    assert(etc.valid());
    assert(etc.compressedInternalFormat==0x9274u);
    assert(!etc.sampledLinear);
    assert(etc.compressedLevels.size()==1);
    assert(etc.byteSize()==8);

    TexturePixels srgb;
    assert(rendering::decodeKtx2GpuCompressed(makeKtx(148,0,8),srgb,&error));
    assert(srgb.compressedInternalFormat==0x9275u);
    assert(srgb.sampledLinear);

    TexturePixels astc;
    assert(rendering::decodeKtx2GpuCompressed(makeKtx(157,0,16),astc,&error));
    assert(astc.compressedInternalFormat==0x93B0u);

    TexturePixels basis;
    assert(!rendering::decodeKtx2GpuCompressed(makeKtx(0,1,16),basis,&error));
    assert(!error.empty());
    assert(!basis.valid());
    return 0;
}
