#include "simd_pixels.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#define V64_PIXEL_X86 1
#else
#define V64_PIXEL_X86 0
#endif
#if defined(__clang__) || defined(__GNUC__)
#define V64_SSE2 __attribute__((target("sse2")))
#define V64_SSSE3 __attribute__((target("ssse3")))
#define V64_AVX2 __attribute__((target("avx2")))
#else
#define V64_SSE2
#define V64_SSSE3
#define V64_AVX2
#endif

namespace {
using Expand = void (*)(uint16_t, uint8_t, uint8_t, uint8_t *);
using Palette = void (*)(const uint8_t *, const uint32_t *, uint8_t *, size_t);
using Swizzle = void (*)(uint8_t *, size_t);
using Mix = void (*)(const float *, const float *, const float *, const float *, const float *, float, int16_t *, size_t);
std::atomic<unsigned> level{0};
std::atomic<Expand> expandFn{nullptr};
std::atomic<Palette> rgbFn{nullptr}, bgraFn{nullptr};
std::atomic<Swizzle> swizzleFn{nullptr};
std::atomic<Mix> mixFn{nullptr};

void expandScalar(uint16_t map, uint8_t one, uint8_t zero, uint8_t *out)
{
    for (unsigned i = 0; i < 16; ++i) out[i] = map & (0x8000u >> i) ? one : zero;
}
void rgbScalar(const uint8_t *indices, const uint32_t *palette, uint8_t *out, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        const uint32_t color = palette[indices[i]];
        out[i*3] = static_cast<uint8_t>(color);
        out[i*3+1] = static_cast<uint8_t>(color >> 8);
        out[i*3+2] = static_cast<uint8_t>(color >> 16);
    }
}
void bgraScalar(const uint8_t *indices, const uint32_t *palette, uint8_t *out, size_t count)
{
    for (size_t i = 0; i < count; ++i) std::memcpy(out + i*4, palette + indices[i], 4);
}
void swizzleScalar(uint8_t *pixels, size_t count)
{
    for (size_t i = 0; i < count; ++i) std::swap(pixels[i*4], pixels[i*4+2]);
}
void mixScalar(const float *l0, const float *r0, const float *l1, const float *r1,
    const float *frac, float volume, int16_t *out, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        const float left = (l0[i] + (l1[i] - l0[i]) * frac[i]) * volume;
        const float right = (r0[i] + (r1[i] - r0[i]) * frac[i]) * volume;
        out[i*2] = static_cast<int16_t>(std::clamp(left*32767.0f, -32768.0f, 32767.0f));
        out[i*2+1] = static_cast<int16_t>(std::clamp(right*32767.0f, -32768.0f, 32767.0f));
    }
}

#if V64_PIXEL_X86
V64_SSE2 void expandSse2(uint16_t map, uint8_t one, uint8_t zero, uint8_t *out)
{
    const __m128i bits = _mm_set1_epi16(static_cast<short>(map));
    const __m128i high = _mm_setr_epi16(-32768, 0x4000, 0x2000, 0x1000, 0x800, 0x400, 0x200, 0x100);
    const __m128i low = _mm_setr_epi16(0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1);
    const __m128i zeros = _mm_setzero_si128();
    const __m128i selectZero = _mm_packs_epi16(
        _mm_cmpeq_epi16(_mm_and_si128(bits, high), zeros),
        _mm_cmpeq_epi16(_mm_and_si128(bits, low), zeros));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out), _mm_or_si128(
        _mm_and_si128(selectZero, _mm_set1_epi8(static_cast<char>(zero))),
        _mm_andnot_si128(selectZero, _mm_set1_epi8(static_cast<char>(one)))));
}
V64_SSSE3 void expandSsse3(uint16_t map, uint8_t one, uint8_t zero, uint8_t *out)
{
    const __m128i source = _mm_set1_epi16(static_cast<short>(map));
    const __m128i selectors = _mm_setr_epi8(1,1,1,1,1,1,1,1,0,0,0,0,0,0,0,0);
    const __m128i masks = _mm_setr_epi8(-128,64,32,16,8,4,2,1,-128,64,32,16,8,4,2,1);
    const __m128i chooseZero = _mm_cmpeq_epi8(
        _mm_and_si128(_mm_shuffle_epi8(source, selectors), masks), _mm_setzero_si128());
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out), _mm_or_si128(
        _mm_and_si128(chooseZero, _mm_set1_epi8(static_cast<char>(zero))),
        _mm_andnot_si128(chooseZero, _mm_set1_epi8(static_cast<char>(one)))));
}
V64_AVX2 void expandAvx2(uint16_t map, uint8_t one, uint8_t zero, uint8_t *out)
{
    const __m256i masks = _mm256_setr_epi16(-32768,0x4000,0x2000,0x1000,0x800,0x400,0x200,0x100,
        0x80,0x40,0x20,0x10,8,4,2,1);
    const __m256i select = _mm256_cmpeq_epi16(
        _mm256_and_si256(_mm256_set1_epi16(static_cast<short>(map)), masks), _mm256_setzero_si256());
    const __m128i chooseZero = _mm_packs_epi16(_mm256_castsi256_si128(select), _mm256_extracti128_si256(select, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out), _mm_or_si128(
        _mm_and_si128(chooseZero, _mm_set1_epi8(static_cast<char>(zero))),
        _mm_andnot_si128(chooseZero, _mm_set1_epi8(static_cast<char>(one)))));
}
V64_SSE2 void bgraSse2(const uint8_t *indices, const uint32_t *palette, uint8_t *out, size_t count)
{
    size_t i = 0;
    for (; count - i >= 4; i += 4) {
        const __m128i colors = _mm_setr_epi32(static_cast<int>(palette[indices[i]]),
            static_cast<int>(palette[indices[i+1]]), static_cast<int>(palette[indices[i+2]]),
            static_cast<int>(palette[indices[i+3]]));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out + i*4), colors);
    }
    bgraScalar(indices+i, palette, out+i*4, count-i);
}
V64_AVX2 void bgraAvx2(const uint8_t *indices, const uint32_t *palette, uint8_t *out, size_t count)
{
    size_t i = 0;
    for (; count-i >= 8; i += 8) {
        const __m256i offsets = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(indices+i)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out+i*4),
            _mm256_i32gather_epi32(reinterpret_cast<const int *>(palette), offsets, 4));
    }
    bgraSse2(indices+i, palette, out+i*4, count-i);
}
V64_SSSE3 void storeRgb12(uint8_t *out, __m128i rgba)
{
    const __m128i rgb = _mm_shuffle_epi8(rgba, _mm_setr_epi8(0,1,2,4,5,6,8,9,10,12,13,14,-128,-128,-128,-128));
    _mm_storel_epi64(reinterpret_cast<__m128i *>(out), rgb);
    const uint32_t tail = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_si128(rgb,8)));
    std::memcpy(out+8, &tail, 4);
}
V64_SSSE3 void rgbSsse3(const uint8_t *indices, const uint32_t *palette, uint8_t *out, size_t count)
{
    size_t i = 0;
    for (; count-i >= 4; i += 4)
        storeRgb12(out+i*3, _mm_setr_epi32(static_cast<int>(palette[indices[i]]),
            static_cast<int>(palette[indices[i+1]]), static_cast<int>(palette[indices[i+2]]),
            static_cast<int>(palette[indices[i+3]])));
    rgbScalar(indices+i, palette, out+i*3, count-i);
}
V64_AVX2 void rgbAvx2(const uint8_t *indices, const uint32_t *palette, uint8_t *out, size_t count)
{
    size_t i = 0;
    for (; count-i >= 8; i += 8) {
        const __m256i offsets = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(indices+i)));
        const __m256i colors = _mm256_i32gather_epi32(reinterpret_cast<const int *>(palette), offsets, 4);
        storeRgb12(out+i*3, _mm256_castsi256_si128(colors));
        storeRgb12(out+i*3+12, _mm256_extracti128_si256(colors,1));
    }
    rgbSsse3(indices+i, palette, out+i*3, count-i);
}
V64_SSE2 void swizzleSse2(uint8_t *pixels, size_t count)
{
    size_t i = 0;
    for (; count-i >= 4; i += 4) {
        const __m128i value = _mm_loadu_si128(reinterpret_cast<const __m128i *>(pixels+i*4));
        const __m128i out = _mm_or_si128(_mm_and_si128(value,_mm_set1_epi32(static_cast<int>(0xff00ff00u))),
            _mm_or_si128(_mm_slli_epi32(_mm_and_si128(value,_mm_set1_epi32(255)),16),
                _mm_srli_epi32(_mm_and_si128(value,_mm_set1_epi32(0x00ff0000)),16)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(pixels+i*4),out);
    }
    swizzleScalar(pixels+i*4,count-i);
}
V64_AVX2 void swizzleAvx2(uint8_t *pixels, size_t count)
{
    const __m128i half = _mm_setr_epi8(2,1,0,3,6,5,4,7,10,9,8,11,14,13,12,15);
    const __m256i mask = _mm256_broadcastsi128_si256(half);
    size_t i = 0;
    for (; count-i >= 8; i += 8)
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(pixels+i*4),
            _mm256_shuffle_epi8(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(pixels+i*4)),mask));
    swizzleSse2(pixels+i*4,count-i);
}
V64_SSE2 __m128i mixChannel4(const float *a, const float *b, const float *frac, float volume)
{
    const __m128 first = _mm_loadu_ps(a);
    const __m128 value = _mm_mul_ps(_mm_add_ps(first,
        _mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(b), first), _mm_loadu_ps(frac))), _mm_set1_ps(volume));
    return _mm_cvttps_epi32(_mm_min_ps(_mm_set1_ps(32767.0f),
        _mm_max_ps(_mm_set1_ps(-32768.0f), _mm_mul_ps(value, _mm_set1_ps(32767.0f)))));
}
V64_SSE2 void mixSse2(const float *l0, const float *r0, const float *l1, const float *r1,
    const float *frac, float volume, int16_t *out, size_t count)
{
    size_t i = 0;
    for (; count-i >= 4; i += 4) {
        const __m128i packed = _mm_packs_epi32(mixChannel4(l0+i,l1+i,frac+i,volume),
            mixChannel4(r0+i,r1+i,frac+i,volume));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out+i*2),
            _mm_unpacklo_epi16(packed,_mm_srli_si128(packed,8)));
    }
    mixScalar(l0+i,r0+i,l1+i,r1+i,frac+i,volume,out+i*2,count-i);
}
V64_AVX2 __m256i mixChannel8(const float *a, const float *b, const float *frac, float volume)
{
    const __m256 first = _mm256_loadu_ps(a);
    const __m256 value = _mm256_mul_ps(_mm256_add_ps(first,
        _mm256_mul_ps(_mm256_sub_ps(_mm256_loadu_ps(b),first),_mm256_loadu_ps(frac))),_mm256_set1_ps(volume));
    return _mm256_cvttps_epi32(_mm256_min_ps(_mm256_set1_ps(32767.0f),
        _mm256_max_ps(_mm256_set1_ps(-32768.0f),_mm256_mul_ps(value,_mm256_set1_ps(32767.0f)))));
}
V64_AVX2 void mixAvx2(const float *l0, const float *r0, const float *l1, const float *r1,
    const float *frac, float volume, int16_t *out, size_t count)
{
    if (count < 8) { mixSse2(l0,r0,l1,r1,frac,volume,out,count); return; }
    const __m256i left = mixChannel8(l0,l1,frac,volume), right = mixChannel8(r0,r1,frac,volume);
    for (unsigned half = 0; half < 2; ++half) {
        const __m128i l = half ? _mm256_extracti128_si256(left,1) : _mm256_castsi256_si128(left);
        const __m128i r = half ? _mm256_extracti128_si256(right,1) : _mm256_castsi256_si128(right);
        const __m128i packed = _mm_packs_epi32(l,r);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out+half*8),
            _mm_unpacklo_epi16(packed,_mm_srli_si128(packed,8)));
    }
}

#endif
} // namespace

void setPixelSimdLevel(unsigned selected)
{
    level.store((std::min)(selected,3u), std::memory_order_relaxed);
    expandFn.store(nullptr,std::memory_order_release);
    rgbFn.store(nullptr,std::memory_order_release);
    bgraFn.store(nullptr,std::memory_order_release);
    swizzleFn.store(nullptr,std::memory_order_release);
    mixFn.store(nullptr,std::memory_order_release);
}
void expandVdxTile(uint16_t map, uint8_t one, uint8_t zero, uint8_t *out)
{
    if (one == zero) { std::memset(out, one, 16); return; }
    auto fn = expandFn.load(std::memory_order_acquire);
    if (!fn) {
        fn = expandScalar;
#if V64_PIXEL_X86
        const auto selected = level.load(std::memory_order_relaxed);
        if (selected >= 3) fn = expandAvx2;
        else if (selected >= 2) fn = expandSsse3;
        else if (selected >= 1) fn = expandSse2;
#endif
        expandFn.store(fn,std::memory_order_release);
    }
    fn(map,one,zero,out);
}
void materializeIndexedRgb(std::span<const uint8_t> indices, std::span<const RGBColor> palette, std::span<uint8_t> out)
{
    if (indices.empty() || palette.size() < 256 || out.size() != indices.size()*3) return;
    alignas(32) std::array<uint32_t,256> colors;
    for (size_t i=0;i<colors.size();++i) colors[i]=uint32_t(palette[i].r)|(uint32_t(palette[i].g)<<8)|(uint32_t(palette[i].b)<<16);
    auto fn=rgbFn.load(std::memory_order_acquire);
    if (!fn) {
        fn=rgbScalar;
#if V64_PIXEL_X86
        const auto selected=level.load(std::memory_order_relaxed);
        if (selected>=3) fn=rgbAvx2; else if (selected>=2) fn=rgbSsse3;
#endif
        rgbFn.store(fn,std::memory_order_release);
    }
    fn(indices.data(),colors.data(),out.data(),indices.size());
}
void convertIndexedRowToBGRA(const uint8_t *indices,const uint32_t *palette,uint8_t *out,size_t count)
{
    auto fn=bgraFn.load(std::memory_order_acquire);
    if (!fn) {
        fn=bgraScalar;
#if V64_PIXEL_X86
        const auto selected=level.load(std::memory_order_relaxed);
        if (selected>=3) fn=bgraAvx2; else if (selected>=1) fn=bgraSse2;
#endif
        bgraFn.store(fn,std::memory_order_release);
    }
    fn(indices,palette,out,count);
}
void swizzleBGRAtoRGBA(uint8_t *pixels,size_t count)
{
    auto fn=swizzleFn.load(std::memory_order_acquire);
    if (!fn) {
        fn=swizzleScalar;
#if V64_PIXEL_X86
        const auto selected=level.load(std::memory_order_relaxed);
        if (selected>=3) fn=swizzleAvx2; else if (selected>=1) fn=swizzleSse2;
#endif
        swizzleFn.store(fn,std::memory_order_release);
    }
    fn(pixels,count);
}
void interpolatePcmBatch(const float *l0,const float *r0,const float *l1,const float *r1,
    const float *frac,float volume,int16_t *out,size_t count)
{
    auto fn=mixFn.load(std::memory_order_acquire);
    if (!fn) {
        fn=mixScalar;
#if V64_PIXEL_X86
        const auto selected=level.load(std::memory_order_relaxed);
        if (selected>=3) fn=mixAvx2; else if (selected>=1) fn=mixSse2;
#endif
        mixFn.store(fn,std::memory_order_release);
    }
    fn(l0,r0,l1,r1,frac,volume,out,count);
}
