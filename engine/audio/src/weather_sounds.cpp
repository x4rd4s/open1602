// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/audio/weather_sounds.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

namespace o1602::audio {

namespace {

constexpr float kPi = 3.14159265F;

/// A one-pole low-pass filter's coefficient for `cutoff` Hz.
float low_pass(float cutoff) noexcept {
    return 1.0F - std::exp(-2.0F * kPi * cutoff / static_cast<float>(kWeatherRate));
}

/// `signal` scaled so its loudest sample is `peak` (of full scale), as 16-bit samples.
annokit::audio::Pcm to_pcm(const std::vector<float>& signal, float peak) {
    float loudest = 0.0F;
    for (const float s : signal) {
        loudest = std::max(loudest, std::fabs(s));
    }
    const float gain = loudest > 0.0F ? peak * 32767.0F / loudest : 0.0F;
    annokit::audio::Pcm pcm;
    pcm.rate = kWeatherRate;
    pcm.channels = 1;
    pcm.samples.reserve(signal.size());
    for (const float s : signal) {
        pcm.samples.push_back(static_cast<std::int16_t>(std::lround(std::clamp(s * gain, -32767.0F, 32767.0F))));
    }
    return pcm;
}

}  // namespace

annokit::audio::Pcm rain_loop() {
    constexpr std::size_t kFrames = kWeatherRate * 6;
    constexpr std::size_t kSeam = kWeatherRate / 2;  ///< the extra end laid over the start
    std::mt19937 random(1602);                       // the sounds' own numbers, not the game's
    std::uniform_real_distribution<float> white(-1.0F, 1.0F);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    std::vector<float> s(kFrames + kSeam, 0.0F);
    // The steady hiss: noise without its highest and lowest parts.
    const float hiss_low = low_pass(3500.0F);
    const float hiss_high = low_pass(300.0F);
    float lp = 0.0F;
    float hp = 0.0F;
    for (float& v : s) {
        lp += hiss_low * (white(random) - lp);
        hp += hiss_high * (lp - hp);
        v = 0.6F * (lp - hp);
    }
    // Drops: short ticks of brighter noise, a few hundred a second, each at its own loudness.
    const float tick_low = low_pass(6000.0F);
    for (std::size_t n = 0; n < 6 * 350; ++n) {
        const auto at = static_cast<std::size_t>(unit(random) * static_cast<float>(s.size() - 200));
        const float loud = 0.15F + 0.85F * unit(random) * unit(random);
        const float decay = 0.93F + 0.04F * unit(random);
        float env = loud;
        float f = 0.0F;
        for (std::size_t i = 0; i < 200 && env > 0.002F; ++i) {
            f += tick_low * (white(random) - f);
            s[at + i] += env * f;
            env *= decay;
        }
    }
    // The end fades out over the start fading in: the loop has no seam.
    std::vector<float> out(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(kFrames));
    for (std::size_t i = 0; i < kSeam; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSeam);
        out[i] = out[i] * std::sqrt(t) + s[kFrames + i] * std::sqrt(1.0F - t);
    }
    return to_pcm(out, 0.6F);
}

annokit::audio::Pcm thunder(std::uint32_t variant, bool near) {
    constexpr std::size_t kFrames = kWeatherRate * 6;
    std::mt19937 random(7 + variant * 31 + (near ? 1U : 0U));
    std::uniform_real_distribution<float> white(-1.0F, 1.0F);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    std::vector<float> s(kFrames, 0.0F);
    // The rumble: deep noise (white noise summed up, leaking slowly), duller from afar.
    const float rumble_low = low_pass(near ? 260.0F : 140.0F);
    // It rolls: a few swells at their own times and loudness over a slow decay.
    struct Swell {
        float at;
        float width;
        float loud;
    };
    std::vector<Swell> swells;
    const int count = 3 + static_cast<int>(unit(random) * 3.0F);
    for (int i = 0; i < count; ++i) {
        swells.push_back(
            Swell{0.15F + 3.0F * unit(random) * unit(random), 0.15F + 0.5F * unit(random), 0.4F + 0.6F * unit(random)});
    }
    float brown = 0.0F;
    float lp = 0.0F;
    float lp2 = 0.0F;
    for (std::size_t i = 0; i < kFrames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kWeatherRate);
        brown = 0.995F * brown + 0.1F * white(random);
        lp += rumble_low * (brown - lp);
        lp2 += rumble_low * (lp - lp2);
        float env = std::exp(-t / 1.6F) * std::min(1.0F, t / 0.08F);
        for (const Swell& w : swells) {
            const float d = (t - w.at) / w.width;
            env += w.loud * std::exp(-d * d);
        }
        // Silence at the very end, so a cut never clicks.
        env *= std::min(1.0F, (6.0F - t) / 0.5F);
        s[i] = lp2 * env;
    }
    if (near) {
        // The crack of a close strike: a tearing crackle, not a single snap (a snap of bright noise
        // sounds like a click). Mid-range noise, gated by a level that jumps every few milliseconds
        // and is smoothed so no gate edge clicks, rising over 15 ms and dying within half a second.
        const float band_low = low_pass(2500.0F);
        const float band_high = low_pass(200.0F);
        const float gate_smooth = low_pass(400.0F);
        float loudest = 0.0F;
        for (const float v : s) {
            loudest = std::max(loudest, std::fabs(v));
        }
        float lo = 0.0F;
        float lo2 = 0.0F;
        float hi = 0.0F;
        float gate = 0.0F;
        float target = 0.0F;
        std::size_t next_jump = 0;
        for (std::size_t i = 0; i < kWeatherRate / 2; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kWeatherRate);
            if (i == next_jump) {
                const float u = unit(random);
                target = i == 0 ? 1.0F : u * u;  // the strike itself is the loudest
                next_jump += kWeatherRate / 400 + static_cast<std::size_t>(unit(random) * kWeatherRate / 60);
            }
            gate += gate_smooth * (target - gate);
            lo += band_low * (white(random) - lo);
            lo2 += band_low * (lo - lo2);
            hi += band_high * (lo2 - hi);
            const float env = std::exp(-t / 0.12F) * std::min(1.0F, t / 0.015F);
            s[i] += 3.0F * loudest * (lo2 - hi) * gate * env;
        }
    }
    return to_pcm(s, 0.9F);
}

}  // namespace o1602::audio
