// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/windows.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include "o1602/render/seasons.hpp"
#include "o1602/render/world_renderer.hpp"

namespace o1602::render {

namespace {

struct Pixel {
    float h = 0.0F;  ///< degrees, 0 .. 360
    float s = 0.0F;
    float v = 0.0F;
    bool opaque = false;
};

Pixel pixel_at(std::span<const std::uint8_t> rgba, std::size_t p) noexcept {
    const float r = rgba[p * 4] / 255.0F;
    const float g = rgba[p * 4 + 1] / 255.0F;
    const float b = rgba[p * 4 + 2] / 255.0F;
    const float hi = std::max({r, g, b});
    const float lo = std::min({r, g, b});
    const float d = hi - lo;
    Pixel out{0.0F, hi > 0.0F ? d / hi : 0.0F, hi, rgba[p * 4 + 3] != 0};
    if (d > 0.0F) {
        if (hi == r) {
            out.h = 60.0F * ((g - b) / d + (g < b ? 6.0F : 0.0F));
        } else if (hi == g) {
            out.h = 60.0F * ((b - r) / d + 2.0F);
        } else {
            out.h = 60.0F * ((r - g) / d + 4.0F);
        }
    }
    return out;
}

bool in_hue(const Pixel& p, float lo, float hi) noexcept {
    return p.h >= lo && p.h <= hi;
}

/// Sunlit glass: the clear blue of the panes on a building's light side. Not the fully saturated
/// blue of awnings and flags.
bool lit_glass(const Pixel& p) noexcept {
    return p.opaque && in_hue(p, 195.0F, 225.0F) && p.s >= 0.6F && p.s <= 0.9F && p.v >= 0.3F && p.v <= 0.8F;
}

/// Glass: near black, a little lighter if bluish (the smaller pictures blend it), or sunlit blue.
/// Lighter greys are no glass: shaded walls, slate roofs and stone have them too.
bool glass(const Pixel& p, const WindowRules& rules) noexcept {
    return p.opaque && (p.v <= rules.max_dark_value ||
                        (p.v <= rules.max_dark_blue_value && in_hue(p, 140.0F, 260.0F)) || lit_glass(p));
}

}  // namespace

WindowRules WindowRules::for_zoom(std::uint32_t zoom) noexcept {
    WindowRules rules;
    if (zoom == 1) {
        rules.min_area = 2;
        rules.max_area = 15;
        rules.min_side = 1;
        rules.max_side = 6;
    } else if (zoom >= 2) {
        rules.min_area = 1;
        rules.max_area = 3;
        rules.min_side = 1;
        rules.max_side = 2;
    }
    return rules;
}

std::vector<std::uint16_t> find_windows(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height,
                                        const WindowRules& rules, std::uint16_t& count) {
    count = 0;
    const std::size_t n = std::size_t{width} * height;
    std::vector<std::uint16_t> out(n, 0);
    if (rgba.size() < n * 4) {
        return out;
    }
    std::vector<Pixel> px(n);
    std::vector<std::uint8_t> candidate(n, 0);
    for (std::size_t p = 0; p < n; ++p) {
        px[p] = pixel_at(rgba, p);
        candidate[p] = glass(px[p], rules) ? 1 : 0;
    }
    std::vector<std::uint8_t> seen(n, 0);
    std::vector<std::size_t> pane;
    std::vector<std::size_t> stack;
    constexpr std::array<std::array<int, 2>, 4> kSides{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
    for (std::size_t start = 0; start < n; ++start) {
        if (candidate[start] == 0 || seen[start] != 0) {
            continue;
        }
        // The pane: the glass pixels joined to this one.
        pane.clear();
        stack.assign(1, start);
        seen[start] = 1;
        bool torn = false;  // touches a transparent pixel
        std::uint32_t x0 = width;
        std::uint32_t y0 = height;
        std::uint32_t x1 = 0;
        std::uint32_t y1 = 0;
        while (!stack.empty()) {
            const std::size_t p = stack.back();
            stack.pop_back();
            pane.push_back(p);
            const auto x = static_cast<std::uint32_t>(p % width);
            const auto y = static_cast<std::uint32_t>(p / width);
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x);
            y1 = std::max(y1, y);
            for (const auto& [dx, dy] : kSides) {
                const auto nx = static_cast<std::int64_t>(x) + dx;
                const auto ny = static_cast<std::int64_t>(y) + dy;
                if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                    continue;  // the sprite's edge: the next tile's sprite goes on
                }
                const auto q = static_cast<std::size_t>(ny) * width + static_cast<std::size_t>(nx);
                if (!px[q].opaque) {
                    torn = true;
                } else if (candidate[q] != 0 && seen[q] == 0) {
                    seen[q] = 1;
                    stack.push_back(q);
                }
            }
        }
        const std::uint32_t w = x1 - x0 + 1;
        const std::uint32_t h = y1 - y0 + 1;
        if (torn || pane.size() < rules.min_area || pane.size() > rules.max_area || std::min(w, h) < rules.min_side ||
            std::max(w, h) > rules.max_side ||
            static_cast<float>(pane.size()) < rules.min_fill * static_cast<float>(w * h)) {
            continue;
        }
        // The wall: the opaque pixels around the pane (8 neighbours). Around dark glass lighter than
        // it, around sunlit glass anything but glass.
        float glass_v = 0.0F;
        std::size_t lit = 0;
        for (const std::size_t p : pane) {
            glass_v += px[p].v;
            lit += lit_glass(px[p]) ? 1U : 0U;
        }
        glass_v /= static_cast<float>(pane.size());
        const bool sunlit = lit * 2 > pane.size();
        std::size_t wall = 0;
        std::size_t around = 0;
        const std::uint32_t bx0 = x0 > 0 ? x0 - 1 : 0;
        const std::uint32_t by0 = y0 > 0 ? y0 - 1 : 0;
        const std::uint32_t bx1 = std::min(x1 + 1, width - 1);
        const std::uint32_t by1 = std::min(y1 + 1, height - 1);
        for (std::uint32_t y = by0; y <= by1; ++y) {
            for (std::uint32_t x = bx0; x <= bx1; ++x) {
                const std::size_t q = std::size_t{y} * width + x;
                if (seen[q] != 0 && std::find(pane.begin(), pane.end(), q) != pane.end()) {
                    continue;  // the pane itself
                }
                ++around;
                if (sunlit ? px[q].opaque && !glass(px[q], rules)
                           : px[q].opaque && px[q].v >= glass_v + rules.min_wall_contrast) {
                    ++wall;
                }
            }
        }
        if (around == 0 || static_cast<float>(wall) < rules.min_wall_share * static_cast<float>(around)) {
            continue;  // in a shadow or among more dark pixels: no window
        }
        ++count;
        for (const std::size_t p : pane) {
            out[p] = count;
        }
        if (count == 0xFFFF) {
            break;
        }
    }
    return out;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> lit_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) { return lit_at_night(b); });
}

}  // namespace o1602::render
