// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/audio/weather_sounds.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include "annokit/audio/sound_file.hpp"
#include "annokit/core/embedded_file.hpp"

namespace o1602::audio {

// data/sounds/*.ogg, compiled in (engine/audio/CMakeLists.txt).
namespace sounds {
extern const annokit::core::EmbeddedFile kEmbeddedFiles[];
extern const std::size_t kEmbeddedFileCount;
}  // namespace sounds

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
    // The recording of one strike at medium distance: a clap, then the rumble rolling away.
    annokit::audio::Pcm out;
    out.rate = kWeatherRate;
    const annokit::core::EmbeddedFile* file = nullptr;
    for (std::size_t i = 0; i < sounds::kEmbeddedFileCount; ++i) {
        if (std::string_view(sounds::kEmbeddedFiles[i].name) == "thunder") {
            file = &sounds::kEmbeddedFiles[i];
        }
    }
    if (file == nullptr) {
        return out;
    }
    auto decoded = annokit::audio::decode_sound(std::span(file->data, file->size));
    if (!decoded || decoded->channels != 1 || decoded->rate != kWeatherRate || decoded->samples.empty()) {
        return out;  // the file is part of the build; a test catches a broken one
    }
    const std::vector<std::int16_t>& in = decoded->samples;
    // Every other variant a tenth deeper and longer, so two claps in a row differ.
    const float step = variant % 2U == 0U ? 1.0F : 0.9F;
    const auto frames = static_cast<std::size_t>(static_cast<float>(in.size() - 1) / step);
    std::vector<float> s(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const float at = static_cast<float>(i) * step;
        const auto j = static_cast<std::size_t>(at);
        const float f = at - static_cast<float>(j);
        s[i] = static_cast<float>(in[j]) * (1.0F - f) + static_cast<float>(in[j + 1]) * f;
    }
    if (!near) {
        // From afar only the deep rumble arrives: the clap's highs are filtered away.
        const float dull = low_pass(400.0F);
        float lp = 0.0F;
        float lp2 = 0.0F;
        for (float& v : s) {
            lp += dull * (v - lp);
            lp2 += dull * (lp - lp2);
            v = lp2;
        }
    }
    return to_pcm(s, 0.9F);
}

}  // namespace o1602::audio
