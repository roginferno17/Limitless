// Limitless - multithreaded BGRA -> NV12 converter.
// Fast path: AVX2 vectorized BT.601 limited-range conversion directly from the mapped staging
// texture (srcPitch may differ from sw*4). Scalar fallback handles tiled/odd geometry.
// This translation unit is compiled with /arch:AVX2 (host CPU: Intel i7-12700H, AVX2 capable).
#include <immintrin.h>

#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace {

class BandPool {
    std::mutex mu;
    std::condition_variable cvStart, cvDone;
    int gen = 0;
    int remaining = 0;
    bool quit = false;
    std::function<void(int)> job;
    std::vector<std::thread> threads;

public:
    explicit BandPool(int workers) {
        for (int i = 0; i < workers; i++) {
            threads.emplace_back([this, i]() {
                int seen = 0;
                for (;;) {
                    std::function<void(int)> j;
                    {
                        std::unique_lock<std::mutex> lk(mu);
                        cvStart.wait(lk, [&] { return quit || gen != seen; });
                        if (quit) return;
                        seen = gen;
                        j = job;
                    }
                    j(i + 1);
                    {
                        std::lock_guard<std::mutex> lk(mu);
                        if (--remaining == 0) cvDone.notify_one();
                    }
                }
            });
        }
    }
    void run(const std::function<void(int)>& j, int totalBands) {
        {
            std::lock_guard<std::mutex> lk(mu);
            job = j;
            remaining = totalBands - 1;
            gen++;
        }
        cvStart.notify_all();
        j(0);
        std::unique_lock<std::mutex> lk(mu);
        cvDone.wait(lk, [&] { return remaining == 0; });
    }
    ~BandPool() {
        {
            std::lock_guard<std::mutex> lk(mu);
            quit = true;
        }
        cvStart.notify_all();
        for (auto& th : threads) th.join();
    }
};

constexpr int kBands = 4; // 3 workers + calling thread
BandPool g_convPool(kBands - 1);

inline __m128i luma8Avx2(__m256i px, __m256i mFF, __m256i cR, __m256i cG, __m256i cB, __m256i c128, __m256i c16) {
    __m256i b = _mm256_and_si256(px, mFF);
    __m256i g = _mm256_and_si256(_mm256_srli_epi32(px, 8), mFF);
    __m256i r = _mm256_and_si256(_mm256_srli_epi32(px, 16), mFF);
    __m256i y = _mm256_add_epi32(_mm256_mullo_epi32(r, cR), _mm256_mullo_epi32(g, cG));
    y = _mm256_add_epi32(y, _mm256_mullo_epi32(b, cB));
    y = _mm256_srai_epi32(_mm256_add_epi32(y, c128), 8);
    y = _mm256_add_epi32(y, c16);
    __m128i lo = _mm256_castsi256_si128(y);
    __m128i hi = _mm256_extracti128_si256(y, 1);
    __m128i p16 = _mm_packus_epi32(lo, hi);
    return _mm_packus_epi16(p16, p16);
}

inline __m128i uv8Avx2(__m256i px0, __m256i px1, __m256i mFF) {
    // Vertical average (rounded), then 2-pixel horizontal pair sums -> 4 chroma samples.
    const __m256i av = _mm256_avg_epu8(px0, px1);
    const __m256i b = _mm256_and_si256(av, mFF);
    const __m256i g = _mm256_and_si256(_mm256_srli_epi32(av, 8), mFF);
    const __m256i r = _mm256_and_si256(_mm256_srli_epi32(av, 16), mFF);
    const __m256i idx = _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);
    auto pairs = [&](__m256i v) -> __m128i {
        __m256i s = _mm256_add_epi32(v, _mm256_shuffle_epi32(v, 0xB1));
        return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(s, idx));
    };
    __m128i bs = pairs(b), gs = pairs(g), rs = pairs(r);
    const __m128i cU_R = _mm_set1_epi32(-38), cU_G = _mm_set1_epi32(-74), cU_B = _mm_set1_epi32(112);
    const __m128i cV_R = _mm_set1_epi32(112), cV_G = _mm_set1_epi32(-94), cV_B = _mm_set1_epi32(-18);
    const __m128i c512 = _mm_set1_epi32(512), c128s = _mm_set1_epi32(128);
    __m128i u = _mm_add_epi32(_mm_add_epi32(_mm_mullo_epi32(bs, cU_B), _mm_mullo_epi32(gs, cU_G)), _mm_mullo_epi32(rs, cU_R));
    u = _mm_add_epi32(_mm_srai_epi32(_mm_add_epi32(u, c512), 10), c128s);
    __m128i vv = _mm_add_epi32(_mm_add_epi32(_mm_mullo_epi32(rs, cV_R), _mm_mullo_epi32(gs, cV_G)), _mm_mullo_epi32(bs, cV_B));
    vv = _mm_add_epi32(_mm_srai_epi32(_mm_add_epi32(vv, c512), 10), c128s);
    __m128i u16 = _mm_packus_epi32(u, u);
    __m128i v16 = _mm_packus_epi32(vv, vv);
    __m128i u8 = _mm_packus_epi16(u16, u16);
    __m128i v8 = _mm_packus_epi16(v16, v16);
    return _mm_unpacklo_epi8(u8, v8);
}

inline void convertRowPairAvx2(const uint8_t* r0, const uint8_t* r1, int dw, uint8_t* yRow0, uint8_t* yRow1, uint8_t* uvRow) {
    const __m256i mFF = _mm256_set1_epi32(0xFF);
    const __m256i cR = _mm256_set1_epi32(66);
    const __m256i cG = _mm256_set1_epi32(129);
    const __m256i cB = _mm256_set1_epi32(25);
    const __m256i c128 = _mm256_set1_epi32(128);
    const __m256i c16 = _mm256_set1_epi32(16);
    for (int x = 0; x < dw; x += 8) {
        __m256i px0 = _mm256_loadu_si256((const __m256i*)(r0 + (size_t)x * 4));
        __m256i px1 = _mm256_loadu_si256((const __m256i*)(r1 + (size_t)x * 4));
        __m128i y0 = luma8Avx2(px0, mFF, cR, cG, cB, c128, c16);
        __m128i y1 = luma8Avx2(px1, mFF, cR, cG, cB, c128, c16);
        _mm_storel_epi64((__m128i*)(yRow0 + x), y0);
        _mm_storel_epi64((__m128i*)(yRow1 + x), y1);
        __m128i uv = uv8Avx2(px0, px1, mFF);
        _mm_storel_epi64((__m128i*)(uvRow + x), uv);
    }
}

inline uint8_t lumaScalar(const uint8_t* p) {
    return (uint8_t)(((66 * p[2] + 129 * p[1] + 25 * p[0] + 128) >> 8) + 16);
}

} // namespace

// srcPitch: bytes per source row (>= sw*4). bgra points at the mapped staging texture.
void convertBgraToNv12(const uint8_t* bgra, int srcPitch, int sw, int sh, uint8_t* nv12, int dw, int dh, int activeH, int barTop) {
    uint8_t* Y = nv12;
    uint8_t* UV = nv12 + (size_t)dw * dh;
    for (int y = 0; y < barTop && y < dh; y++) memset(Y + (size_t)y * dw, 16, dw);
    for (int y = barTop + activeH; y < dh; y++) memset(Y + (size_t)y * dw, 16, dw);
    for (int uy = 0; uy < dh / 2; uy++) {
        int y0 = uy * 2;
        if (y0 < barTop || y0 >= barTop + activeH) memset(UV + (size_t)uy * dw, 128, dw);
    }
    const bool fast = (sw == dw && activeH == sh);
    const bool fastAvx = fast && (dw % 8 == 0) && (srcPitch % 4 == 0);
    const float fy = (float)sh / (float)(activeH > 0 ? activeH : 1);
    std::vector<int> xmap;
    if (!fast) {
        xmap.resize(dw);
        for (int x = 0; x < dw; x++) {
            int sx = (int)((float)x * sw / dw);
            if (sx >= sw) sx = sw - 1;
            xmap[x] = sx * 4;
        }
    }
    auto bandJob = [&](int band) {
        int yStart = (activeH * band / kBands) & ~1;
        int yEnd = (band == kBands - 1) ? (activeH & ~1) : ((activeH * (band + 1) / kBands) & ~1);
        if (fastAvx) {
            for (int y = yStart; y < yEnd; y += 2) {
                int dy = barTop + y;
                int sy1 = (y + 1 < sh) ? y + 1 : y;
                const uint8_t* r0 = bgra + (size_t)y * srcPitch;
                const uint8_t* r1 = bgra + (size_t)sy1 * srcPitch;
                uint8_t* yRow0 = Y + (size_t)dy * dw;
                uint8_t* yRow1 = Y + (size_t)(dy + 1) * dw;
                uint8_t* uvRow = UV + (size_t)(dy / 2) * dw;
                convertRowPairAvx2(r0, r1, dw, yRow0, yRow1, uvRow);
            }
        } else if (fast) {
            for (int y = yStart; y < yEnd; y += 2) {
                int dy = barTop + y;
                int sy1 = (y + 1 < sh) ? y + 1 : y;
                const uint8_t* r0 = bgra + (size_t)y * srcPitch;
                const uint8_t* r1 = bgra + (size_t)sy1 * srcPitch;
                uint8_t* yRow0 = Y + (size_t)dy * dw;
                uint8_t* yRow1 = (dy + 1 < dh) ? Y + (size_t)(dy + 1) * dw : nullptr;
                for (int x = 0; x < dw; x++) yRow0[x] = lumaScalar(r0 + (size_t)x * 4);
                if (yRow1) {
                    for (int x = 0; x < dw; x++) yRow1[x] = lumaScalar(r1 + (size_t)x * 4);
                }
                uint8_t* uvRow = UV + (size_t)(dy / 2) * dw;
                for (int x = 0; x < dw; x += 2) {
                    const uint8_t* a = r0 + (size_t)x * 4;
                    const uint8_t* b = r1 + (size_t)x * 4;
                    int B = (a[0] + b[0] + a[4] + b[4]) >> 2;
                    int G = (a[1] + b[1] + a[5] + b[5]) >> 2;
                    int R = (a[2] + b[2] + a[6] + b[6]) >> 2;
                    uvRow[x] = (uint8_t)(((-38 * R - 74 * G + 112 * B + 128) >> 8) + 128);
                    uvRow[x + 1] = (uint8_t)(((112 * R - 94 * G - 18 * B + 128) >> 8) + 128);
                }
            }
        } else {
            for (int y = yStart; y < yEnd; y++) {
                int dy = barTop + y;
                int sy = (int)(y * fy);
                if (sy >= sh) sy = sh - 1;
                const uint8_t* srcRow = bgra + (size_t)sy * srcPitch;
                uint8_t* yRow = Y + (size_t)dy * dw;
                for (int x = 0; x < dw; x++) yRow[x] = lumaScalar(srcRow + xmap[x]);
                if ((y & 1) == 0 && (sy + 1) < sh) {
                    const uint8_t* r1 = bgra + (size_t)(sy + 1) * srcPitch;
                    uint8_t* uvRow = UV + (size_t)(dy / 2) * dw;
                    for (int x = 0; x < dw; x += 2) {
                        int xi = (x + 1 < dw) ? x + 1 : x;
                        const uint8_t* p0 = srcRow + xmap[x];
                        const uint8_t* p1 = r1 + xmap[x];
                        const uint8_t* p2 = srcRow + xmap[xi];
                        const uint8_t* p3 = r1 + xmap[xi];
                        int B = (p0[0] + p1[0] + p2[0] + p3[0]) >> 2;
                        int G = (p0[1] + p1[1] + p2[1] + p3[1]) >> 2;
                        int R = (p0[2] + p1[2] + p2[2] + p3[2]) >> 2;
                        uvRow[x] = (uint8_t)(((-38 * R - 74 * G + 112 * B + 128) >> 8) + 128);
                        uvRow[x + 1] = (uint8_t)(((112 * R - 94 * G - 18 * B + 128) >> 8) + 128);
                    }
                }
            }
        }
    };
    g_convPool.run(bandJob, kBands);
}
