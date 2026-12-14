// SPDX-License-Identifier: GPL-3.0-or-later
// The weather's sounds, made in code (audio::rain_loop, audio::thunder).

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

TEST_CASE("weather sounds: thunder rolls and dies away, a near one cracks first") {
    const annokit::audio::Pcm near = audio::thunder(0, true);
    const annokit::audio::Pcm far = audio::thunder(2, false);
    REQUIRE(near.samples.size() > audio::kWeatherRate);
    CHECK(near.samples == audio::thunder(0, true).samples);
    CHECK(near.samples != audio::thunder(1, true).samples);  // variants differ
    const std::size_t n = near.samples.size();
    const std::size_t crack = audio::kWeatherRate / 10;
    CHECK(rms(near, 0, crack) > rms(far, 0, crack));
    CHECK(rms(near, n - audio::kWeatherRate / 20, n) < 200.0);  // silent at the end: a cut never clicks
    CHECK(rms(far, 0, n) > 1000.0);
}

TEST_CASE("weather sounds: a near thunder's crack is no click and leaves the rumble loud") {
    const std::size_t r = audio::kWeatherRate;
    for (const std::uint32_t v : {0U, 1U}) {
        const annokit::audio::Pcm near = audio::thunder(v, true);
        const annokit::audio::Pcm far = audio::thunder(v + 2, false);
        // A snap that jumps across most of the range in one sample is heard as a click.
        int largest = 0;
        for (std::size_t i = 1; i < near.samples.size(); ++i) {
            largest = std::max(largest, std::abs(near.samples[i] - near.samples[i - 1]));
        }
        CHECK(largest < 24000);
        // The crack is not so loud that the rumble after it is scaled down to a murmur.
        CHECK(rms(near, 3 * r / 10, r) > 0.5 * rms(far, 3 * r / 10, r));
    }
}
