// SPDX-License-Identifier: GPL-3.0-or-later
// When a good an improved computer's houses would want after their rise holds the rise
// (ai_planner.cpp, ascent_ready): only where the class would not be content without it.

#include "../../engine/sim/src/ai/ai_engine.hpp"
#include "../test_framework.hpp"

#include "o1602/sim/world.hpp"

using namespace o1602;
using sim::ai::Engine;

TEST_CASE("ai ascent: citizens rise without one of their four goods, not without two") {
    // Prozent 71 (share 90) and four goods, as the citizens of the original: 3 * 128 against
    // 128 * 90 * 4 / 128 = 360 is content, 2 * 128 is not (91).
    assets::ResidentClass citizens;
    citizens.share = 90;
    citizens.needs = {{19, 1}, {18, 1}, {15, 1}, {16, 1}};
    sim::City c;
    c.tax_rate = {128, 128, 128};
    CHECK(Engine::content_without(c, citizens, 2, 0));
    CHECK(Engine::content_without(c, citizens, 2, 1));
    CHECK(!Engine::content_without(c, citizens, 2, 2));
    // At a high tax rate one missing good is already too many (curve[192] = 352).
    c.tax_rate[2] = 192;
    CHECK(!Engine::content_without(c, citizens, 2, 1));
    // A class not yet in the city's rates counts at the normal rate.
    c.tax_rate.resize(2);
    CHECK(Engine::content_without(c, citizens, 2, 1));
}
