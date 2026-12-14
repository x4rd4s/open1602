// SPDX-License-Identifier: GPL-3.0-or-later
// The weather's sounds: rain made in code (audio::rain_loop), thunder from a recording (audio::thunder).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "../test_framework.hpp"

#include "o1602/audio/weather_sounds.hpp"

using namespace o1602;

namespace {
double rms(const annokit::audio::Pcm& p, std::size_t from, std::size_t to) {
    double sum = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        sum += static_cast<double>(p.samples[i]) * p.samples[i];
    }
    return std::sqrt(sum / static_cast<double>(to - from));
}
}  // namespace

TEST_CASE("weather sounds: the rain loops without a click and the same every time") {
    const annokit::audio::Pcm rain = audio::rain_loop();
    REQUIRE(rain.channels == 1);
    CHECK(rain.rate == audio::kWeatherRate);
    CHECK(rain.duration_ms() >= 4000);
    CHECK(rain.samples == audio::rain_loop().samples);
    // Its end runs into its start: no step larger than the noise makes anyway.
    int largest = 0;
    for (std::size_t i = 1; i < rain.samples.size(); ++i) {
        largest = std::max(largest, std::abs(rain.samples[i] - rain.samples[i - 1]));
    }
    CHECK(std::abs(rain.samples.front() - rain.samples.back()) <= largest);
    // Steady: no part much louder or quieter than another.
    const std::size_t n = rain.samples.size();
    const double first = rms(rain, 0, n / 2);
    const double second = rms(rain, n / 2, n);
    CHECK(first > 1000.0);
    CHECK(std::fabs(first - second) < 0.25 * first);
}

TEST_CASE("weather sounds: thunder is the recording, a near one bright, a far one dull") {
    const annokit::audio::Pcm near = audio::thunder(0, true);
    const annokit::audio::Pcm far = audio::thunder(2, false);
    REQUIRE(near.samples.size() > 10 * audio::kWeatherRate);  // the recording decoded
    CHECK(near.rate == audio::kWeatherRate);
    CHECK(near.samples == audio::thunder(0, true).samples);
    CHECK(audio::thunder(1, true).samples.size() > near.samples.size());  // the deeper variant
    const std::size_t n = near.samples.size();
    CHECK(rms(near, n - audio::kWeatherRate / 20, n) < 200.0);  // silent at the end: a cut never clicks
    // The far one has lost the highs: far fewer large steps from one sample to the next.
    const auto roughness = [](const annokit::audio::Pcm& p) {
        double sum = 0.0;
        for (std::size_t i = 1; i < p.samples.size(); ++i) {
            sum += std::abs(p.samples[i] - p.samples[i - 1]);
        }
        return sum / static_cast<double>(p.samples.size());
    };
    CHECK(roughness(far) < 0.5 * roughness(near));
    CHECK(rms(far, 0, far.samples.size()) > 1000.0);
}
