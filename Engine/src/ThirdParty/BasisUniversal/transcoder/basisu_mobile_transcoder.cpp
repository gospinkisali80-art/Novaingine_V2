// Basis Universal KTX2 transcoder build for Android.
#if defined(__ANDROID__)
#define BASISD_SUPPORT_BC7 0
#define BASISD_SUPPORT_ATC 0
#define BASISD_SUPPORT_PVRTC2 0
#endif
#define BASISD_SUPPORT_FXT1 0
#ifndef BASISD_SUPPORT_KTX2
#define BASISD_SUPPORT_KTX2 1
#endif
#ifndef BASISD_SUPPORT_KTX2_ZSTD
#define BASISD_SUPPORT_KTX2_ZSTD 1
#endif

#include "basisu_transcoder.cpp"
