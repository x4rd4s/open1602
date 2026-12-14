// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/windows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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
    return p.opaque &&
           (p.v <= rules.max_dark_value || (p.v <= rules.max_dark_blue_value && in_hue(p, 140.0F, 260.0F)) ||
            (rules.blue_glass && lit_glass(p)));
}

}  // namespace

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
            std::max(w, h) > rules.max_side || h < std::max(rules.min_height, w) ||
            static_cast<float>(pane.size()) < rules.min_fill * static_cast<float>(w * h)) {
            continue;
        }
        // Under the open sky (a chimney's mouth): few opaque pixels above the pane's top in a column.
        // The sprite's top edge counts as covered (the building goes on in the sprite above).
        bool open_sky = false;
        for (const std::size_t p : pane) {
            const auto x = static_cast<std::uint32_t>(p % width);
            auto y = static_cast<std::uint32_t>(p / width);
            if (y > 0 && candidate[std::size_t{y - 1} * width + x] != 0) {
                continue;  // not the pane's top in this column
            }
            std::uint32_t cover = 0;
            while (y > 0 && cover < rules.min_cover && px[std::size_t{y - 1} * width + x].opaque) {
                --y;
                ++cover;
            }
            if (y > 0 && cover < rules.min_cover) {
                open_sky = true;
                break;
            }
        }
        if (open_sky) {
            continue;
        }
        // The wall: the opaque pixels around the pane (8 neighbours). Around dark glass lighter than
        // it, around sunlit glass anything but glass.
        float glass_v = 0.0F;
        std::size_t black = 0;
        std::size_t lit = 0;
        for (const std::size_t p : pane) {
            glass_v += px[p].v;
            lit += lit_glass(px[p]) ? 1U : 0U;
            black += px[p].v <= rules.max_black_value ? 1U : 0U;
        }
        glass_v /= static_cast<float>(pane.size());
        const bool sunlit = lit * 2 > pane.size();
        if (!sunlit && black < rules.min_black) {
            continue;  // a gap in a slate roof or a shaded corner, not glass
        }
        if (sunlit && height - 1 - y1 < rules.min_blue_below) {
            continue;  // blue paving on the ground
        }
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

namespace {

/// A well-mixed 32-bit number from `x` (lowbias32).
std::uint32_t mix(std::uint32_t x) noexcept {
    x ^= x >> 16U;
    x *= 0x7feb352dU;
    x ^= x >> 15U;
    x *= 0x846ca68bU;
    x ^= x >> 16U;
    return x;
}

/// The panes `ids` of a sprite `lw` x `lh` on the same sprite `scale` times smaller (`rgba`,
/// `w` x `h`), both standing on their bottom row: a pixel belongs to the pane that covers most of
/// its block, if at least a quarter of it, and is opaque.
std::vector<std::uint16_t> shrink_windows(const std::vector<std::uint16_t>& ids, std::uint32_t lw, std::uint32_t lh,
                                          std::span<const std::uint8_t> rgba, std::uint32_t w, std::uint32_t h,
                                          std::uint32_t scale) {
    std::vector<std::uint16_t> out(std::size_t{w} * h, 0);
    std::array<std::pair<std::uint16_t, std::uint32_t>, 16> seen{};  // pane, pixels; scale is at most 4
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::size_t p = std::size_t{y} * w + x;
            if (rgba[p * 4 + 3] == 0) {
                continue;
            }
            std::size_t kinds = 0;
            for (std::uint32_t by = 0; by < scale; ++by) {
                const std::uint64_t from_bottom = std::uint64_t{h - 1 - y} * scale + by;
                if (from_bottom >= lh) {
                    break;
                }
                const auto ly = static_cast<std::uint32_t>(lh - 1 - from_bottom);
                for (std::uint32_t bx = 0; bx < scale && x * scale + bx < lw; ++bx) {
                    const std::uint16_t id = ids[std::size_t{ly} * lw + x * scale + bx];
                    if (id == 0) {
                        continue;
                    }
                    std::size_t k = 0;
                    while (k < kinds && seen[k].first != id) {
                        ++k;
                    }
                    if (k == kinds) {
                        seen[kinds++] = {id, 0};
                    }
                    ++seen[k].second;
                }
            }
            std::uint32_t most = 0;
            for (std::size_t k = 0; k < kinds; ++k) {
                if (seen[k].second > most) {
                    most = seen[k].second;
                    out[p] = seen[k].first;
                }
            }
            if (most * 4 < scale * scale) {
                out[p] = 0;
            }
        }
    }
    return out;
}

/// Pixels of the soft glow on the wall around a lit pane, in the largest pictures.
constexpr std::uint32_t kHalo = 6;
/// Opacity of the glow right beside a pane; it fades with the square of the distance.
constexpr float kHaloAlpha = 120.0F;
/// Share of the panes lit in each picture.
constexpr std::array<float, kWindowVariants> kLitShare{0.55F, 0.75F, 0.9F};
/// The night_glow by which every window is lit; the first light up at 1.
constexpr std::uint32_t kLastLit = 200;

}  // namespace

WindowLightSource::WindowLightSource(const SpriteSource& terrain, const Ranges& lit, const Ranges& dark_glass,
                                     const WindowRules& rules, const SpriteSource* large, std::uint32_t scale) {
    if (large == nullptr || scale < 2 || scale > 4) {  // the zoom levels are 2 and 4 times smaller
        large = &terrain;
        scale = 1;
    }
    m_halo = (kHalo + scale - 1) / scale;
    WindowRules dark_rules = rules;
    dark_rules.blue_glass = false;
    const auto in = [](const Ranges& ranges, std::uint32_t sprite) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& r) {
            return sprite >= r.first && std::uint64_t{sprite} < std::uint64_t{r.first} + r.second;
        });
    };
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint8_t> large_rgba;
    for (const auto& [first, n] : lit) {
        for (std::uint64_t i = first; i < std::uint64_t{first} + n && i < terrain.count(); ++i) {
            const auto sprite = static_cast<std::uint32_t>(i);
            std::uint32_t w = 0;
            std::uint32_t h = 0;
            terrain.size(sprite, w, h);
            if (w == 0 || h == 0 || !terrain.pixels(sprite, rgba)) {
                continue;
            }
            std::uint32_t lw = w;
            std::uint32_t lh = h;
            if (scale > 1) {
                if (sprite >= large->count()) {
                    continue;
                }
                large->size(sprite, lw, lh);
                if (lw == 0 || lh == 0 || !large->pixels(sprite, large_rgba)) {
                    continue;
                }
            }
            std::uint16_t panes = 0;
            const WindowRules& r = in(dark_glass, sprite) ? dark_rules : rules;
            auto ids = find_windows(scale > 1 ? large_rgba : rgba, lw, lh, r, panes);
            if (panes == 0) {
                continue;
            }
            if (scale > 1) {
                ids = shrink_windows(ids, lw, lh, rgba, w, h, scale);
            }
            std::uint32_t x0 = w;
            std::uint32_t y0 = h;
            std::uint32_t x1 = 0;
            std::uint32_t y1 = 0;
            for (std::uint32_t y = 0; y < h; ++y) {
                for (std::uint32_t x = 0; x < w; ++x) {
                    if (ids[std::size_t{y} * w + x] != 0) {
                        x0 = std::min(x0, x);
                        y0 = std::min(y0, y);
                        x1 = std::max(x1, x);
                        y1 = std::max(y1, y);
                    }
                }
            }
            if (x1 < x0) {
                continue;  // the smaller picture kept none of the panes
            }
            Box box;
            box.sprite = sprite;
            box.x = x0 > m_halo ? x0 - m_halo : 0;
            box.y = y0 > m_halo ? y0 - m_halo : 0;
            box.width = std::min(x1 + m_halo, w - 1) - box.x + 1;
            box.height = std::min(y1 + m_halo, h - 1) - box.y + 1;
            box.sprite_height = h;
            box.cells.resize(std::size_t{box.width} * box.height);
            for (std::uint32_t y = 0; y < box.height; ++y) {
                for (std::uint32_t x = 0; x < box.width; ++x) {
                    const std::size_t p = std::size_t{box.y + y} * w + box.x + x;
                    const std::uint16_t id = ids[p];
                    box.cells[std::size_t{y} * box.width + x] =
                        id != 0 ? static_cast<std::uint16_t>(std::min(id + 1, 0xFFFF)) : (rgba[p * 4 + 3] != 0 ? 1 : 0);
                }
            }
            m_boxes.push_back(std::move(box));
        }
    }
}

void WindowLightSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = 0;
    height = 0;
    if (i < count()) {
        width = m_boxes[i / kWindowVariants].width;
        height = m_boxes[i / kWindowVariants].height;
    }
}

bool WindowLightSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (i >= count()) {
        return false;
    }
    const Box& box = m_boxes[i / kWindowVariants];
    const std::uint32_t variant = i % kWindowVariants;
    const auto lit = [&](std::uint16_t cell) {
        if (cell < 2) {
            return false;
        }
        const std::uint32_t h = mix(box.sprite * 2654435761U ^ (cell * 40503U) ^ (variant * 0x9e3779b9U));
        return static_cast<float>(h >> 8U) / static_cast<float>(1U << 24U) < kLitShare[variant];
    };
    rgba.assign(std::size_t{box.width} * box.height * 4, 0);
    for (std::uint32_t y = 0; y < box.height; ++y) {
        for (std::uint32_t x = 0; x < box.width; ++x) {
            const std::uint16_t cell = box.cells[std::size_t{y} * box.width + x];
            std::uint8_t* out = &rgba[(std::size_t{y} * box.width + x) * 4];
            if (lit(cell)) {
                out[0] = 255;
                out[1] = 206;
                out[2] = 122;
                out[3] = 255;
                continue;
            }
            if (cell != 1) {
                continue;  // transparent, or a dark pane
            }
            // The wall around a lit pane: a soft glow, fading away from it.
            const std::uint32_t r = m_halo;
            std::uint32_t nearest = (r + 1) * (r + 1);  // squared distance
            for (std::uint32_t ny = y > r ? y - r : 0; ny <= std::min(y + r, box.height - 1); ++ny) {
                for (std::uint32_t nx = x > r ? x - r : 0; nx <= std::min(x + r, box.width - 1); ++nx) {
                    if (lit(box.cells[std::size_t{ny} * box.width + nx])) {
                        const std::uint32_t dx = nx > x ? nx - x : x - nx;
                        const std::uint32_t dy = ny > y ? ny - y : y - ny;
                        nearest = std::min(nearest, dx * dx + dy * dy);
                    }
                }
            }
            const float fade = 1.0F - std::sqrt(static_cast<float>(nearest)) / static_cast<float>(r + 1);
            if (fade > 0.0F) {
                out[0] = 255;
                out[1] = 170;
                out[2] = 80;
                out[3] = static_cast<std::uint8_t>(std::lround(kHaloAlpha * fade * fade));
            }
        }
    }
    return true;
}

WindowLightTable WindowLightSource::table(std::uint32_t base) const {
    WindowLightTable out;
    for (std::size_t k = 0; k < m_boxes.size(); ++k) {
        const Box& b = m_boxes[k];
        out.emplace(
            b.sprite,
            WindowLight{base + static_cast<std::uint32_t>(k) * kWindowVariants, static_cast<std::int32_t>(b.x),
                        static_cast<std::int32_t>(b.y + b.height) - static_cast<std::int32_t>(b.sprite_height)});
    }
    return out;
}

void window_light_commands(std::span<const DrawCommand> map, const WindowLightTable& table, std::uint8_t glow,
                           Zoom zoom, std::vector<DrawCommand>& out) {
    // The place on the smallest zoom level's grid: the same at every zoom level.
    const int to_small = 2 - static_cast<int>(zoom);
    out.clear();
    for (const DrawCommand& c : map) {
        if (c.overlay() || c.mode == DrawCommand::Mode::Shadow) {
            continue;
        }
        DrawCommand shape = c;
        shape.mode = DrawCommand::Mode::Shadow;
        const bool see_through = c.mode == DrawCommand::Mode::Translucent || c.mode == DrawCommand::Mode::Tinted;
        shape.tint = assets::Rgba{0, 0, 0, see_through ? c.tint.a : std::uint8_t{255}};
        out.push_back(shape);
        if (c.mode != DrawCommand::Mode::Normal && c.mode != DrawCommand::Mode::Dimmed) {
            continue;
        }
        const auto it = table.find(c.sprite);
        if (it == table.end()) {
            continue;
        }
        const std::uint32_t place = mix(static_cast<std::uint32_t>(c.x >> to_small) * 73856093U ^
                                        static_cast<std::uint32_t>(c.y >> to_small) * 19349663U);
        if (glow < 1 + (place >> 8U) % kLastLit) {
            continue;  // not lit yet in the evening, or out already in the morning
        }
        DrawCommand light = c;
        light.mode = DrawCommand::Mode::Normal;
        light.cut_bottom = 0;
        light.sprite = it->second.first + place % kWindowVariants;
        light.x = c.x + it->second.dx;
        light.y = c.y + it->second.dy;
        out.push_back(light);
    }
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> lit_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) { return lit_at_night(b); });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> dark_glass_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) {
        return lit_at_night(b) && (b.prod_kind == assets::prod::kMarket || b.prod_kind == assets::prod::kTower);
    });
}

}  // namespace o1602::render
