#pragma once

// Limitless tablet-audio DSP engine (Session 59).
// In-house FxSound-style profile processor for the SPEAKER OVERRIDE stream:
// 10-band profile EQ, Clarity presence/high-shelf, Bass shelf/peak, mid/side
// surround widening, stereo ambience reverb, upward dynamic leveler and a
// 2 ms lookahead safety limiter. Header-only / standard C++ so it can be
// unit-tested independently from the Windows host.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace AudioFx {

constexpr int kEffectCount = 5;
constexpr int kEqBands = 10;
constexpr int kProfileCount = 9;

enum EffectIndex : int {
    kClarity = 0,
    kAmbience = 1,
    kSurround = 2,
    kDynamic = 3,
    kBass = 4,
};

struct Profile {
    const char* id;
    const char* name;
    int effects[kEffectCount]; // 0..100 = slider 0.0..10.0
    float eqDb[kEqBands];
};

// Values are intentionally conservative; profiles never rely on hard clipping.
inline constexpr Profile kProfiles[kProfileCount] = {
    {"general", "GENERAL",
     {45, 20, 35, 45, 40},
     {1.0f, 1.2f, 0.8f, 0.2f, 0.0f, 0.4f, 0.8f, 1.0f, 0.8f, 0.6f}},
    {"music", "MUSIC",
     {50, 30, 50, 40, 60},
     {2.2f, 2.4f, 1.4f, 0.2f, -0.2f, 0.3f, 1.0f, 1.6f, 1.4f, 1.0f}},
    {"voice", "VOICE",
     {70, 5, 10, 65, 10},
     {-2.5f, -1.8f, -0.8f, 0.2f, 1.2f, 2.2f, 1.8f, 1.0f, 0.2f, -0.4f}},
    {"streaming", "STREAMING",
     {50, 15, 30, 75, 30},
     {-0.6f, 0.2f, 0.8f, 1.0f, 0.8f, 1.2f, 1.2f, 0.8f, 0.4f, 0.2f}},
    {"gaming", "GAMING",
     {65, 10, 65, 45, 55},
     {1.2f, 1.8f, 0.8f, -0.4f, -0.2f, 0.8f, 1.8f, 2.2f, 1.6f, 1.0f}},
    {"movies", "MOVIES",
     {45, 50, 60, 65, 60},
     {2.0f, 1.8f, 0.8f, 0.0f, -0.2f, 0.4f, 1.0f, 1.4f, 1.2f, 0.8f}},
    {"classic", "CLASSIC",
     {55, 40, 40, 60, 60},
     {2.6f, 2.2f, 1.0f, -0.2f, -0.4f, 0.4f, 1.2f, 2.0f, 1.8f, 1.2f}},
    {"light", "LIGHT",
     {30, 10, 20, 25, 20},
     {0.6f, 0.8f, 0.4f, 0.0f, 0.0f, 0.2f, 0.4f, 0.6f, 0.4f, 0.2f}},
    {"bassboost", "BASS BOOST",
     {30, 10, 25, 45, 90},
     {5.0f, 4.5f, 2.5f, 0.5f, 0.0f, 0.2f, 0.4f, 0.6f, 0.4f, 0.2f}},
};

inline constexpr float kEqFreqs[kEqBands] = {
    115.0f, 230.0f, 460.0f, 920.0f, 1840.0f, 3200.0f, 5000.0f, 7600.0f, 11000.0f, 13000.0f
};

struct Config {
    bool enabled = true;
    int profile = 0;
    int values[kEffectCount] = {45, 20, 35, 45, 40};

    bool operator==(const Config& o) const {
        if (enabled != o.enabled || profile != o.profile) return false;
        for (int i = 0; i < kEffectCount; i++) if (values[i] != o.values[i]) return false;
        return true;
    }
    bool operator!=(const Config& o) const { return !(*this == o); }
};

inline int clampProfile(int p) { return (p >= 0 && p < kProfileCount) ? p : 0; }
inline int clampEffectValue(int v) { return std::clamp(v, 0, 100); }

inline void applyProfile(Config& cfg, int profile) {
    int p = clampProfile(profile);
    cfg.profile = p;
    for (int i = 0; i < kEffectCount; i++) cfg.values[i] = kProfiles[p].effects[i];
}

inline Config defaultConfig() {
    Config c;
    c.enabled = true;
    applyProfile(c, 0);
    return c;
}

inline Config sanitizedConfig(Config c) {
    c.profile = clampProfile(c.profile);
    for (int i = 0; i < kEffectCount; i++) c.values[i] = clampEffectValue(c.values[i]);
    return c;
}

struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() { z1 = z2 = 0.0f; }
    void identity() {
        b0 = 1.0f; b1 = b2 = a1 = a2 = 0.0f;
    }
    inline float process(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void normalize(double b0d, double b1d, double b2d, double a0d, double a1d, double a2d) {
        if (std::abs(a0d) < 1e-12) { identity(); return; }
        b0 = (float)(b0d / a0d);
        b1 = (float)(b1d / a0d);
        b2 = (float)(b2d / a0d);
        a1 = (float)(a1d / a0d);
        a2 = (float)(a2d / a0d);
    }

    void setPeaking(double sr, double f0, double q, double db) {
        if (std::abs(db) < 0.02) { identity(); return; }
        const double w0 = 2.0 * 3.14159265358979323846 * std::clamp(f0, 10.0, sr * 0.45) / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double A = std::pow(10.0, db / 40.0);
        const double alpha = sw / (2.0 * std::max(0.1, q));
        normalize(1.0 + alpha * A, -2.0 * cw, 1.0 - alpha * A,
                  1.0 + alpha / A, -2.0 * cw, 1.0 - alpha / A);
    }

    void setLowShelf(double sr, double f0, double q, double db) {
        if (std::abs(db) < 0.02) { identity(); return; }
        const double w0 = 2.0 * 3.14159265358979323846 * std::clamp(f0, 10.0, sr * 0.45) / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double A = std::pow(10.0, db / 40.0);
        const double alpha = sw / (2.0 * std::max(0.1, q));
        const double sA = std::sqrt(A);
        normalize(A * ((A + 1.0) - (A - 1.0) * cw + 2.0 * sA * alpha),
                  2.0 * A * ((A - 1.0) - (A + 1.0) * cw),
                  A * ((A + 1.0) - (A - 1.0) * cw - 2.0 * sA * alpha),
                  (A + 1.0) + (A - 1.0) * cw + 2.0 * sA * alpha,
                  -2.0 * ((A - 1.0) + (A + 1.0) * cw),
                  (A + 1.0) + (A - 1.0) * cw - 2.0 * sA * alpha);
    }

    void setHighShelf(double sr, double f0, double q, double db) {
        if (std::abs(db) < 0.02) { identity(); return; }
        const double w0 = 2.0 * 3.14159265358979323846 * std::clamp(f0, 10.0, sr * 0.45) / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double A = std::pow(10.0, db / 40.0);
        const double alpha = sw / (2.0 * std::max(0.1, q));
        const double sA = std::sqrt(A);
        normalize(A * ((A + 1.0) + (A - 1.0) * cw + 2.0 * sA * alpha),
                  -2.0 * A * ((A - 1.0) + (A + 1.0) * cw),
                  A * ((A + 1.0) + (A - 1.0) * cw - 2.0 * sA * alpha),
                  (A + 1.0) - (A - 1.0) * cw + 2.0 * sA * alpha,
                  2.0 * ((A - 1.0) - (A + 1.0) * cw),
                  (A + 1.0) - (A - 1.0) * cw - 2.0 * sA * alpha);
    }

    void setHighpass(double sr, double f0, double q) {
        const double w0 = 2.0 * 3.14159265358979323846 * std::clamp(f0, 5.0, sr * 0.45) / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double alpha = sw / (2.0 * std::max(0.1, q));
        normalize((1.0 + cw) * 0.5, -(1.0 + cw), (1.0 + cw) * 0.5,
                  1.0 + alpha, -2.0 * cw, 1.0 - alpha);
    }
};

struct CombFilter {
    std::vector<float> line;
    int pos = 0;
    float store = 0.0f;
    float feedback = 0.80f;
    float damp = 0.25f;

    void init(int len) {
        line.assign(std::max(1, len), 0.0f);
        pos = 0;
        store = 0.0f;
    }
    inline float process(float in) {
        float out = line[pos];
        store = out * (1.0f - damp) + store * damp;
        line[pos] = in + store * feedback;
        if (++pos >= (int)line.size()) pos = 0;
        return out;
    }
};

struct AllpassFilter {
    std::vector<float> line;
    int pos = 0;

    void init(int len) {
        line.assign(std::max(1, len), 0.0f);
        pos = 0;
    }
    inline float process(float in) {
        float bufout = line[pos];
        float out = -in + bufout;
        line[pos] = in + bufout * 0.5f;
        if (++pos >= (int)line.size()) pos = 0;
        return out;
    }
};

class Core {
public:
    static constexpr float kCeiling = 0.92f;

    Core(int sampleRate, const Config& cfg)
        : sr_(std::clamp(sampleRate, 8000, 192000)), cfg_(sanitizedConfig(cfg)) {
        if (!cfg_.enabled) return;
        const double sr = (double)sr_;
        hpL_.setHighpass(sr, 20.0, 0.7071);
        hpR_.setHighpass(sr, 20.0, 0.7071);
        const Profile& prof = kProfiles[cfg_.profile];
        for (int i = 0; i < kEqBands; i++) {
            eqL_[i].setPeaking(sr, kEqFreqs[i], 1.12, prof.eqDb[i]);
            eqR_[i].setPeaking(sr, kEqFreqs[i], 1.12, prof.eqDb[i]);
        }
        const float clarity = cfg_.values[kClarity] * 0.1f; // 0..10
        const float bass = cfg_.values[kBass] * 0.1f;
        clarityPeakL_.setPeaking(sr, 2600.0, 0.9, clarity * 0.22);
        clarityPeakR_.setPeaking(sr, 2600.0, 0.9, clarity * 0.22);
        clarityShelfL_.setHighShelf(sr, 4200.0, 0.7, clarity * 0.55);
        clarityShelfR_.setHighShelf(sr, 4200.0, 0.7, clarity * 0.55);
        bassPeakL_.setPeaking(sr, 70.0, 1.1, bass * 0.32);
        bassPeakR_.setPeaking(sr, 70.0, 1.1, bass * 0.32);
        bassShelfL_.setLowShelf(sr, 110.0, 0.7, bass * 0.55);
        bassShelfR_.setLowShelf(sr, 110.0, 0.7, bass * 0.55);

        surround_ = cfg_.values[kSurround] * 0.01f; // 0..1
        sideDelay_.assign(std::max(1, (int)std::lround(sr * 0.0075)), 0.0f);
        ambience_ = cfg_.values[kAmbience] * 0.01f;
        dynamic_ = cfg_.values[kDynamic] * 0.01f;
        if (ambience_ > 0.0001f) initReverb();
        dynAttack_ = (float)std::exp(-1.0 / (sr * 0.015));
        dynRelease_ = (float)std::exp(-1.0 / (sr * 0.250));
        gainAttack_ = (float)std::exp(-1.0 / (sr * 0.030));
        gainRelease_ = (float)std::exp(-1.0 / (sr * 0.220));
        limN_ = std::max(16, (int)std::lround(sr * 0.002));
        limReset();
    }

    void reset() {
        hpL_.reset(); hpR_.reset();
        for (int i = 0; i < kEqBands; i++) { eqL_[i].reset(); eqR_[i].reset(); }
        clarityPeakL_.reset(); clarityPeakR_.reset();
        clarityShelfL_.reset(); clarityShelfR_.reset();
        bassPeakL_.reset(); bassPeakR_.reset();
        bassShelfL_.reset(); bassShelfR_.reset();
        std::fill(sideDelay_.begin(), sideDelay_.end(), 0.0f);
        sidePos_ = 0;
        if (!combL_.empty()) {
            for (auto& c : combL_) { std::fill(c.line.begin(), c.line.end(), 0.0f); c.pos = 0; c.store = 0.0f; }
            for (auto& c : combR_) { std::fill(c.line.begin(), c.line.end(), 0.0f); c.pos = 0; c.store = 0.0f; }
            for (auto& a : apL_) { std::fill(a.line.begin(), a.line.end(), 0.0f); a.pos = 0; }
            for (auto& a : apR_) { std::fill(a.line.begin(), a.line.end(), 0.0f); a.pos = 0; }
        }
        envPower_ = 0.0f;
        dynGain_ = 1.0f;
        limReset();
    }

    void process(float* left, float* right, int frames) {
        if (!cfg_.enabled) return; // exact passthrough (bypass)
        for (int n = 0; n < frames; n++) {
            float l = left[n];
            float r = right[n];
            // 1) high-pass rumble + profile EQ + Clarity + Bass
            l = hpL_.process(l);
            r = hpR_.process(r);
            for (int b = 0; b < kEqBands; b++) {
                l = eqL_[b].process(l);
                r = eqR_[b].process(r);
            }
            l = clarityPeakL_.process(l);
            r = clarityPeakR_.process(r);
            l = clarityShelfL_.process(l);
            r = clarityShelfR_.process(r);
            l = bassPeakL_.process(l);
            r = bassPeakR_.process(r);
            l = bassShelfL_.process(l);
            r = bassShelfR_.process(r);

            // 2) mid/side surround widening with short side-only decorrelation
            if (surround_ > 0.0001f) {
                float mid = (l + r) * 0.5f;
                float side = (l - r) * 0.5f;
                float delayed = sideDelay_[sidePos_];
                sideDelay_[sidePos_] = side;
                if (++sidePos_ >= (int)sideDelay_.size()) sidePos_ = 0;
                float sideOut = side * (1.0f + 0.55f * surround_) + delayed * (0.22f * surround_);
                l = mid + sideOut;
                r = mid - sideOut;
            }

            // 3) stereo ambience reverb
            if (ambience_ > 0.0001f) {
                float sendL = l, sendR = r;
                float wl = 0.0f, wr = 0.0f;
                for (int c = 0; c < 4; c++) {
                    wl += combL_[c].process(sendL + sendR * 0.15f);
                    wr += combR_[c].process(sendR + sendL * 0.15f);
                }
                wl *= 0.25f;
                wr *= 0.25f;
                wl = apL_[0].process(wl); wl = apL_[1].process(wl);
                wr = apR_[0].process(wr); wr = apR_[1].process(wr);
                const float wet = ambience_ * 0.42f;
                l += wl * wet;
                r += wr * wet;
            }

            // 4) upward dynamic leveler (lifts quiet passages; loud peaks stay controlled)
            if (dynamic_ > 0.0001f) {
                float p = 0.5f * (l * l + r * r);
                float coeff = (p > envPower_) ? dynAttack_ : dynRelease_;
                envPower_ = coeff * envPower_ + (1.0f - coeff) * p;
                float rms = std::sqrt(std::max(envPower_, 1e-20f));
                const float targetRms = 0.19f;
                const float quietRms = 0.035f;
                float t = std::clamp((targetRms - rms) / (targetRms - quietRms), 0.0f, 1.0f);
                float boostDb = t * dynamic_ * 8.5f;
                float targetGain = std::pow(10.0f, boostDb / 20.0f);
                float gc = (targetGain > dynGain_) ? gainAttack_ : gainRelease_;
                dynGain_ = gc * dynGain_ + (1.0f - gc) * targetGain;
                l *= dynGain_;
                r *= dynGain_;
            }

            // 5) lookahead safety limiter (no clipping, 2 ms lookahead)
            const int idx = limPos_;
            const float outL = dlL_[idx];
            const float outR = dlR_[idx];
            const float peak = std::max(std::abs(l), std::abs(r));
            const float reqNew = peak > kCeiling ? (kCeiling / peak) : 1.0f;
            float target = reqNew;
            for (int k = 0; k < limN_; k++) target = std::min(target, reqRing_[k]);
            const float recovered = 1.0f - (1.0f - limGain_) * limRelease_;
            limGain_ = std::min(target, recovered);
            dlL_[idx] = l;
            dlR_[idx] = r;
            reqRing_[idx] = reqNew;
            if (++limPos_ >= limN_) limPos_ = 0;
            left[n] = std::clamp(outL * limGain_, -1.0f, 1.0f);
            right[n] = std::clamp(outR * limGain_, -1.0f, 1.0f);
        }
    }

private:
    void limReset() {
        dlL_.assign(limN_, 0.0f);
        dlR_.assign(limN_, 0.0f);
        reqRing_.assign(limN_, 1.0f);
        limPos_ = 0;
        limGain_ = 1.0f;
        limRelease_ = (float)std::exp(-1.0 / (std::max(8000, sr_) * 0.060));
    }

    void initReverb() {
        static constexpr double kCombMsL[4] = {29.7, 37.1, 41.1, 43.7};
        static constexpr double kCombMsR[4] = {31.3, 35.9, 39.1, 45.6};
        static constexpr double kApMsL[2] = {5.0, 1.7};
        static constexpr double kApMsR[2] = {4.3, 1.9};
        combL_.resize(4); combR_.resize(4);
        apL_.resize(2); apR_.resize(2);
        for (int i = 0; i < 4; i++) {
            combL_[i].init((int)std::lround(sr_ * kCombMsL[i] * 0.001));
            combR_[i].init((int)std::lround(sr_ * kCombMsR[i] * 0.001));
        }
        for (int i = 0; i < 2; i++) {
            apL_[i].init((int)std::lround(sr_ * kApMsL[i] * 0.001));
            apR_[i].init((int)std::lround(sr_ * kApMsR[i] * 0.001));
        }
    }

    int sr_ = 48000;
    Config cfg_{};
    Biquad hpL_, hpR_;
    Biquad eqL_[kEqBands], eqR_[kEqBands];
    Biquad clarityPeakL_, clarityPeakR_, clarityShelfL_, clarityShelfR_;
    Biquad bassPeakL_, bassPeakR_, bassShelfL_, bassShelfR_;
    float surround_ = 0.0f;
    std::vector<float> sideDelay_;
    int sidePos_ = 0;
    float ambience_ = 0.0f;
    std::vector<CombFilter> combL_, combR_;
    std::vector<AllpassFilter> apL_, apR_;
    float dynamic_ = 0.0f;
    float dynAttack_ = 0.0f, dynRelease_ = 0.0f, gainAttack_ = 0.0f, gainRelease_ = 0.0f;
    float envPower_ = 0.0f, dynGain_ = 1.0f;
    int limN_ = 96, limPos_ = 0;
    float limGain_ = 1.0f, limRelease_ = 1.0f;
    std::vector<float> dlL_, dlR_, reqRing_;
};

class Engine {
public:
    explicit Engine(int sampleRate) : sr_(std::clamp(sampleRate, 8000, 192000)) { initScratch(); }
    Engine(int sampleRate, const Config& cfg) : Engine(sampleRate) { setConfig(cfg); }

    void setConfig(const Config& cfg) {
        Config c = sanitizedConfig(cfg);
        if (hasCfg_ && c == cfg_) return;
        cfg_ = c;
        hasCfg_ = true;
        if (!active_) {
            active_ = std::make_unique<Core>(sr_, cfg_);
            return;
        }
        fading_ = std::move(active_);
        active_ = std::make_unique<Core>(sr_, cfg_);
        fadeLen_ = std::max(1, (int)std::lround(sr_ * 0.035));
        fadePos_ = 0;
    }

    void reset() {
        if (active_) active_->reset();
        fading_.reset();
        fadePos_ = fadeLen_ = 0;
    }

    void process(float* left, float* right, int frames) {
        if (!active_ || frames <= 0) return;
        if (!fading_) {
            active_->process(left, right, frames);
            return;
        }
        ensureScratch(frames);
        std::copy(left, left + frames, origL_.begin());
        std::copy(right, right + frames, origR_.begin());
        std::copy(left, left + frames, actL_.begin());
        std::copy(right, right + frames, actR_.begin());
        std::copy(left, left + frames, oldL_.begin());
        std::copy(right, right + frames, oldR_.begin());
        active_->process(actL_.data(), actR_.data(), frames);
        fading_->process(oldL_.data(), oldR_.data(), frames);
        int i = 0;
        for (; i < frames && fadePos_ < fadeLen_; i++, fadePos_++) {
            const float t = (float)fadePos_ / (float)fadeLen_;
            left[i] = oldL_[i] * (1.0f - t) + actL_[i] * t;
            right[i] = oldR_[i] * (1.0f - t) + actR_[i] * t;
        }
        if (i < frames) {
            std::copy(actL_.data() + i, actL_.data() + frames, left + i);
            std::copy(actR_.data() + i, actR_.data() + frames, right + i);
        }
        if (fadePos_ >= fadeLen_) fading_.reset();
    }

    int sampleRate() const { return sr_; }

private:
    void initScratch() { ensureScratch(4096); }
    void ensureScratch(int n) {
        size_t need = (size_t)std::max(n, 1);
        if (origL_.size() < need) {
            origL_.resize(need); origR_.resize(need);
            actL_.resize(need); actR_.resize(need);
            oldL_.resize(need); oldR_.resize(need);
        }
    }

    int sr_ = 48000;
    bool hasCfg_ = false;
    Config cfg_{};
    std::unique_ptr<Core> active_, fading_;
    int fadePos_ = 0, fadeLen_ = 0;
    std::vector<float> origL_, origR_, actL_, actR_, oldL_, oldR_;
};

} // namespace AudioFx
