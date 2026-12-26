// SPDX-License-Identifier: GPL-3.0-or-later
// Runs walkers and compares their figures with and without a view (render::WalkerFigures).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/render/walker_figures.hpp"

namespace o1602::test {

/// Ticks `logistics` and checks that the walkers in view come out the same whether or not the
/// tiles out of view are looked at. The view ends exactly at a walker or just before it.
inline void check_walkers_in_view(sim::Logistics& logistics, const sim::World& world,
                                  const assets::BuildingTable& buildings, const assets::FigureTable& figures) {
    constexpr double kFar = std::numeric_limits<double>::infinity();
    const auto same_picture = [](const render::WalkerFigures& a, const render::WalkerFigures& b,
                                 const render::TileBox& view) {
        const auto drawn = [&view](const render::WalkerFigures& from) {
            std::vector<render::FigureInstance> out;
            for (const render::FigureInstance& f : from.instances()) {
                if (f.crop < render::kCropHidden && view.contains(f.x, f.y)) {
                    out.push_back(f);
                }
            }
            return out;
        };
        const auto x = drawn(a);
        const auto y = drawn(b);
        return std::equal(x.begin(), x.end(), y.begin(), y.end(),
                          [](const render::FigureInstance& f, const render::FigureInstance& g) {
                              return f.x == g.x && f.y == g.y && f.z == g.z && f.figure == g.figure &&
                                     f.anim == g.anim && f.frame == g.frame && f.direction == g.direction &&
                                     f.crop == g.crop && f.island == g.island;
                          });
    };
    const render::TileBox everywhere;
    render::WalkerFigures all;
    render::WalkerFigures culled;
    std::uint32_t left_out = 0;  // ticks in which something out of view was not looked at
    std::uint32_t wrong = 0;
    for (std::uint32_t n = 0; n < 2'000 && logistics.walkers().size() != 0; ++n) {
        all.capture(logistics, world);
        culled.capture(logistics, world);
        logistics.tick();
        all.update(logistics, world, buildings, figures, sim::Logistics::kTickMs, 0.5);
        render::TileBox view;
        view.x1 = -kFar;
        if (!all.instances().empty()) {
            const double x = all.instances()[n / 2 % all.instances().size()].x;
            view.x1 = n % 2 == 0 ? x : std::nextafter(x, -kFar);
        }
        culled.update(logistics, world, buildings, figures, sim::Logistics::kTickMs, 0.5, view);
        wrong += same_picture(all, culled, view) ? 0U : 1U;
        left_out += same_picture(all, culled, everywhere) ? 0U : 1U;
        // The view moves while the game stands.
        view.x1 += 1.0;
        culled.show(world, buildings, view);
        wrong += same_picture(all, culled, view) ? 0U : 1U;
        culled.show(world, buildings, everywhere);
        wrong += same_picture(all, culled, everywhere) ? 0U : 1U;
    }
    CHECK(wrong == 0);
    CHECK(left_out > 0);
}

}  // namespace o1602::test
