// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/windows.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "o1602/assets/building_looks.hpp"
#include "o1602/render/day_light.hpp"
#include "o1602/render/seasons.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/sim/parallel.hpp"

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

/// Adds to `candidate` the dark bars down the middle of narrow black panes: three pixels or more in a
/// column, each between two single black ones.
void join_barred_panes(const std::vector<Pixel>& px, std::uint32_t width, const WindowRules& rules,
                       std::vector<std::uint8_t>& candidate) {
    const std::size_t height = width == 0 ? 0 : px.size() / width;
    const std::vector<std::uint8_t> glass_only = candidate;
    const auto bar = [&](std::size_t x, std::size_t y) {
        const std::size_t p = y * width + x;
        const auto black = [&](std::size_t q) { return px[q].opaque && px[q].v <= rules.max_black_value; };
        return px[p].opaque && glass_only[p] == 0 && px[p].v <= rules.max_bar_value && black(p - 1) && black(p + 1) &&
               (x < 2 || glass_only[p - 2] == 0) && (x + 2 >= width || glass_only[p + 2] == 0);
    };
    for (std::size_t x = 1; x + 1 < width; ++x) {
        std::size_t run = 0;
        for (std::size_t y = 0; y <= height; ++y) {
            if (y < height && bar(x, y)) {
                ++run;
                continue;
            }
            for (std::size_t k = 1; run >= 3 && k <= run; ++k) {
                candidate[(y - k) * width + x] = 1;
            }
            run = 0;
        }
    }
}

/// Numbers in `out`, from `count` on, the connected groups of `candidate` pixels that are panes.
void find_panes(const std::vector<Pixel>& px, std::uint32_t width, std::uint32_t height, const WindowRules& rules,
                const std::vector<std::uint8_t>& candidate, std::vector<std::uint16_t>& out, std::uint16_t& count) {
    const std::size_t n = px.size();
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
            (pane.size() > rules.large_area &&
             static_cast<float>(h) > rules.max_large_height * static_cast<float>(w)) ||
            h < std::max(rules.min_height, w) ||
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
        if (!sunlit && (black < rules.min_black || pane.size() < rules.min_dark_area)) {
            continue;  // a gap in a slate roof, a shaded corner or a chimney's mouth, not glass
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
        const float min_black_share =
            pane.size() <= rules.max_gap_area ? rules.min_black_share : rules.min_large_black_share;
        if (!sunlit && static_cast<float>(wall) < rules.full_wall_share * static_cast<float>(around) &&
            static_cast<float>(black) < min_black_share * static_cast<float>(pane.size())) {
            continue;  // a dark gap at a roof's edge, half in the wall
        }
        ++count;
        for (const std::size_t p : pane) {
            out[p] = count;
        }
        if (count == 0xFFFF) {
            break;
        }
    }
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
    join_barred_panes(px, width, rules, candidate);
    find_panes(px, width, height, rules, candidate, out, count);
    if (rules.blue_glass) {
        // A shaded wall can be as blue as sunlit glass and swallow the dark panes in it: those alone.
        for (std::size_t p = 0; p < n; ++p) {
            candidate[p] = candidate[p] != 0 && out[p] == 0 && !lit_glass(px[p]) ? 1 : 0;
        }
        find_panes(px, width, height, rules, candidate, out, count);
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

/// The light of a lit pane on the map.
constexpr std::array<std::uint8_t, 3> kPaneLight{255, 206, 122};
/// Glass with less blue than this is dark: it adds next to nothing to the light.
constexpr std::uint8_t kBlueGlass = 40;
/// Pixels of the soft glow on the wall around a lit pane, in the largest pictures.
constexpr std::uint32_t kHalo = 6;
/// Opacity of the glow right beside a pane; it fades with the square of the distance.
constexpr float kHaloAlpha = 120.0F;
/// How much brighter (0..255, the brightest channel) a pane of the resting picture is painted on
/// average in a working one to count as lit.
constexpr std::uint32_t kPaintedLift = 64;
/// Warm neighbours (of 8) a pixel that glows at work needs: single specks stay dark.
constexpr int kGlowNear = 3;
/// Opacity of the fire's glow in its middle (FireGlowSource).
constexpr float kFireGlowAlpha = 220.0F;
/// Share of the panes lit in each picture, and of a building that shows few of them.
constexpr std::array<float, kWindowVariants> kLitShare{0.5F, 0.67F, 0.8F};
constexpr std::array<float, kWindowVariants> kFewLitShare{0.55F, 0.75F, 0.9F};
/// Few windows: at most this many in a view of the building, on average.
constexpr std::uint64_t kFewWindows = 8;
/// The night_glow by which every window is lit; the first light up at 1.
constexpr std::uint32_t kLastLit = 200;

/// Marks in `lit` (by pane number) the panes `ids` of the resting picture `rest` that the working
/// picture `work` of the same size paints lit.
void mark_painted_panes(const std::vector<std::uint16_t>& ids, std::span<const std::uint8_t> rest,
                        std::span<const std::uint8_t> work, std::vector<bool>& lit) {
    std::vector<std::uint64_t> lift(lit.size(), 0);
    std::vector<std::uint64_t> size(lit.size(), 0);
    const auto value = [](std::span<const std::uint8_t> rgba, std::size_t p) -> std::uint32_t {
        return std::max({rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2]});
    };
    for (std::size_t p = 0; p < ids.size(); ++p) {
        if (ids[p] != 0) {
            lift[ids[p]] += value(work, p) > value(rest, p) ? value(work, p) - value(rest, p) : 0U;
            ++size[ids[p]];
        }
    }
    for (std::size_t k = 1; k < lit.size(); ++k) {
        if (lift[k] >= kPaintedLift * size[k]) {
            lit[k] = true;
        }
    }
}

/// Keeps of the panes `ids` only those marked in `lit`, numbered anew; `panes` becomes their count.
void keep_panes(std::vector<std::uint16_t>& ids, std::uint16_t& panes, const std::vector<bool>& lit) {
    std::vector<std::uint16_t> renumber(lit.size(), 0);
    panes = 0;
    for (std::size_t k = 1; k < lit.size(); ++k) {
        if (lit[k]) {
            renumber[k] = ++panes;
        }
    }
    std::transform(ids.begin(), ids.end(), ids.begin(), [&](std::uint16_t id) { return renumber[id]; });
}

/// Marks in `ids` (width `width`) as one new pane the pixels outside the panes that the working
/// picture `work` paints warm and lit where the resting picture `rest` is dark, like an open forge.
/// Returns that pane's id, 0 if there are none.
std::uint16_t add_work_glow(std::vector<std::uint16_t>& ids, std::uint16_t& panes, std::uint32_t width,
                            std::span<const std::uint8_t> rest, std::span<const std::uint8_t> work) {
    const std::size_t n = ids.size();
    std::vector<std::uint8_t> warm(n, 0);
    for (std::size_t p = 0; p < n; ++p) {
        if (ids[p] != 0) {
            continue;
        }
        const Pixel was = pixel_at(rest, p);
        const Pixel is = pixel_at(work, p);
        const auto value = [](std::span<const std::uint8_t> rgba, std::size_t q) -> std::uint32_t {
            return std::max({rgba[q * 4], rgba[q * 4 + 1], rgba[q * 4 + 2]});
        };
        warm[p] = was.opaque && is.opaque && value(work, p) >= value(rest, p) + kPaintedLift &&
                  in_hue(is, 15.0F, 65.0F) && is.s >= 0.4F && is.v >= 0.6F;
    }
    const std::size_t height = width == 0 ? 0 : n / width;
    std::vector<std::size_t> glowing;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (warm[y * width + x] == 0) {
                continue;
            }
            int near = 0;
            for (std::size_t yy = y > 0 ? y - 1 : 0; yy <= std::min(y + 1, height - 1); ++yy) {
                for (std::size_t xx = x > 0 ? x - 1 : 0; xx <= std::min<std::size_t>(x + 1, width - 1); ++xx) {
                    near += warm[yy * width + xx];
                }
            }
            if (near >= kGlowNear + 1) {  // counts the pixel itself
                glowing.push_back(y * width + x);
            }
        }
    }
    if (glowing.empty() || panes == 0xFFFE) {
        return 0;
    }
    const std::uint16_t glow = ++panes;
    for (const std::size_t p : glowing) {
        ids[p] = glow;
    }
    return glow;
}

/// The panes of one sprite of a picture whose windows are drawn by hand.
struct DrawnPanes {
    std::uint32_t picture = 0;  ///< its first sprite
    TileSprite tile;
    std::vector<std::uint16_t> ids;  ///< the window's number in the whole picture, 0 none; empty: no such sprite
};

/// Marks the windows of `picture` on its sprites in `large`, each pixel on the front sprite that shows it.
std::vector<DrawnPanes> draw_panes(const SpriteSource& large, const DrawnWindowPicture& picture) {
    constexpr std::int32_t kTileWidth = 64;  // of the largest zoom level
    constexpr std::int32_t kTileHeight = 32;
    struct Placed {
        std::int32_t left = 0;
        std::int32_t top = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;
        std::vector<std::uint8_t> rgba;
    };
    std::vector<DrawnPanes> out;
    std::vector<Placed> placed;
    for (const TileSprite& t : picture.sprites) {
        DrawnPanes& panes = out.emplace_back(DrawnPanes{picture.sprites.front().sprite, t, {}});
        Placed& at = placed.emplace_back();
        std::uint32_t w = 0;
        std::uint32_t h = 0;
        if (t.sprite < large.count()) {
            large.size(t.sprite, w, h);
        }
        if (w == 0 || h == 0 || !large.pixels(t.sprite, at.rgba) || at.rgba.size() < std::size_t{w} * h * 4) {
            continue;
        }
        at.width = static_cast<std::int32_t>(w);
        at.height = static_cast<std::int32_t>(h);
        at.left = (t.x - t.y) * (kTileWidth / 2);
        at.top = (t.x + t.y) * (kTileHeight / 2) + kTileHeight - 1 - at.height;
        panes.ids.assign(std::size_t{w} * h, 0);
    }
    for (std::size_t n = 0; n < picture.windows.size(); ++n) {
        const DrawnWindow& window = picture.windows[n];
        for (std::int32_t y = window.y; y < window.y + window.height; ++y) {
            for (std::int32_t x = window.x; x < window.x + window.width; ++x) {
                std::optional<std::size_t> front;
                std::size_t pixel = 0;
                for (std::size_t k = 0; k < placed.size(); ++k) {
                    const Placed& at = placed[k];
                    if (x < at.left || y < at.top || x >= at.left + at.width || y >= at.top + at.height) {
                        continue;
                    }
                    const std::size_t p = static_cast<std::size_t>(y - at.top) * static_cast<std::size_t>(at.width) +
                                          static_cast<std::size_t>(x - at.left);
                    const auto depth = [&](std::size_t of) { return out[of].tile.x + out[of].tile.y; };
                    if (at.rgba[p * 4 + 3] != 0 && (!front || depth(k) > depth(*front))) {
                        front = k;
                        pixel = p;
                    }
                }
                if (!front) {
                    continue;
                }
                const std::uint8_t* c = &placed[*front].rgba[pixel * 4];
                if (std::max({c[0], c[1], c[2]}) <= window.max_value) {
                    out[*front].ids[pixel] = static_cast<std::uint16_t>(n + 1);
                }
            }
        }
    }
    return out;
}

}  // namespace

WindowLightSource::WindowLightSource(const SpriteSource& terrain, const Ranges& lit, const Ranges& dark_glass,
                                     const WindowRules& rules, const SpriteSource* large, std::uint32_t scale,
                                     const RestFrames& painted, std::span<const LitBuilding> buildings,
                                     const std::atomic<bool>* cancel) {
    if (large == nullptr || scale < 2 || scale > 4) {  // the zoom levels are 2 and 4 times smaller
        large = &terrain;
        scale = 1;
    }
    m_halo = (kHalo + scale - 1) / scale;
    const auto cancelled = [cancel] { return cancel != nullptr && cancel->load(std::memory_order_relaxed); };
    const WindowRules dark_rules = dark_glass_rules(rules);
    const auto in = [](const Ranges& ranges, std::uint32_t sprite) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& r) {
            return sprite >= r.first && std::uint64_t{sprite} < std::uint64_t{r.first} + r.second;
        });
    };
    std::vector<std::uint8_t> large_rgba;
    // A workshop's animation runs through its resting picture and its working ones: all of them light
    // the same panes, those of the resting picture that any working one paints lit, else some of all.
    struct Resting {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> rgba;
        std::vector<std::uint16_t> ids;
        std::uint16_t panes = 0;
        std::vector<bool> lit;  ///< by pane number: painted lit in a working picture
        bool painted = false;   ///< `ids` are the painted panes
    };
    std::unordered_map<std::uint32_t, Resting> resting;
    for (const auto& [work, rest] : painted) {
        if (cancelled()) {
            return;
        }
        if (work >= large->count() || rest >= large->count()) {
            continue;
        }
        const auto [it, added] = resting.try_emplace(rest);
        Resting& r = it->second;
        if (added) {
            large->size(rest, r.width, r.height);
            if (r.width != 0 && r.height != 0 && large->pixels(rest, r.rgba)) {
                r.ids = find_windows(r.rgba, r.width, r.height, in(dark_glass, rest) ? dark_rules : rules, r.panes);
            }
            r.lit.assign(std::size_t{r.panes} + 1, false);
        }
        std::uint32_t w = 0;
        std::uint32_t h = 0;
        large->size(work, w, h);
        if (!r.ids.empty() && w == r.width && h == r.height && large->pixels(work, large_rgba)) {
            mark_painted_panes(r.ids, r.rgba, large_rgba, r.lit);
        }
    }
    for (auto& [sprite, r] : resting) {
        r.painted = std::find(r.lit.begin(), r.lit.end(), true) != r.lit.end();
        if (r.painted) {
            keep_panes(r.ids, r.panes, r.lit);
        }
    }
    std::unordered_map<std::uint32_t, DrawnPanes> drawn;  // by sprite
    for (const LitBuilding& b : buildings) {
        for (const DrawnWindowPicture& picture : b.drawn) {
            for (DrawnPanes& panes : draw_panes(*large, picture)) {
                drawn.insert_or_assign(panes.tile.sprite, std::move(panes));
            }
        }
    }
    std::vector<std::uint32_t> lit_list;
    for (const auto& [first, n] : lit) {
        for (std::uint64_t i = first; i < std::uint64_t{first} + n && i < terrain.count(); ++i) {
            lit_list.push_back(static_cast<std::uint32_t>(i));
        }
    }
    if (lit_list.empty() || cancelled()) {
        return;
    }
    struct Found {
        std::optional<Box> box;
        std::uint32_t windows = 0;
        bool has_windows = false;
    };
    std::vector<Found> found(lit_list.size());
    const std::size_t workers =
        std::min<std::size_t>(std::clamp(std::thread::hardware_concurrency(), 1U, 16U), lit_list.size());
    std::atomic<std::size_t> next{0};
    const auto process = [&] {
        std::vector<std::uint8_t> rgba;
        std::vector<std::uint8_t> lrgba;
        for (std::size_t idx = next++; idx < lit_list.size(); idx = next++) {
            if (cancelled()) {
                return;
            }
            const std::uint32_t sprite = lit_list[idx];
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
                if (lw == 0 || lh == 0 || !large->pixels(sprite, lrgba)) {
                    continue;
                }
            }
            std::uint16_t panes = 0;
            const std::span<const std::uint8_t> found_in = scale > 1 ? lrgba : rgba;
            const auto work = painted.find(sprite);
            const auto by_hand = drawn.find(sprite);
            const std::uint32_t picture = by_hand != drawn.end()  ? by_hand->second.picture
                                          : work != painted.end() ? work->second
                                                                  : sprite;
            const auto rest = resting.find(picture);
            const bool animated = rest != resting.end() && !rest->second.ids.empty() && rest->second.width == lw &&
                                  rest->second.height == lh;
            std::vector<std::uint16_t> ids;
            std::uint16_t glow = 0;
            if (by_hand != drawn.end()) {
                ids = by_hand->second.ids;
                std::vector<std::uint16_t> kinds = ids;
                std::sort(kinds.begin(), kinds.end());
                kinds.erase(std::unique(kinds.begin(), kinds.end()), kinds.end());
                panes = static_cast<std::uint16_t>(kinds.size() - std::min<std::size_t>(1, kinds.size()));
            } else if (animated) {
                ids = rest->second.ids;
                panes = rest->second.panes;
                if (work != painted.end()) {
                    glow = add_work_glow(ids, panes, lw, rest->second.rgba, found_in);
                }
            } else {
                ids = find_windows(found_in, lw, lh, in(dark_glass, sprite) ? dark_rules : rules, panes);
            }
            if (panes == 0) {
                continue;
            }
            found[idx].has_windows = true;
            found[idx].windows = panes - (glow != 0 ? 1U : 0U);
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
            box.picture = picture;
            box.x = x0 > m_halo ? x0 - m_halo : 0;
            box.y = y0 > m_halo ? y0 - m_halo : 0;
            box.width = std::min(x1 + m_halo, w - 1) - box.x + 1;
            box.height = std::min(y1 + m_halo, h - 1) - box.y + 1;
            box.sprite_height = h;
            if (by_hand != drawn.end()) {
                const TileSprite& t = by_hand->second.tile;
                const auto half = static_cast<std::int32_t>(32 / scale);
                box.drawn = true;
                box.place_x = (t.y - t.x) * half;
                box.place_y = -(t.x + t.y) * half / 2;
            }
            box.painted = animated && rest->second.painted;
            box.glow = glow != 0 ? static_cast<std::uint16_t>(glow + 1) : 0;
            box.cells.resize(std::size_t{box.width} * box.height);
            for (std::uint32_t y = 0; y < box.height; ++y) {
                for (std::uint32_t x = 0; x < box.width; ++x) {
                    const std::size_t p = std::size_t{box.y + y} * w + box.x + x;
                    const std::uint16_t id = ids[p];
                    box.cells[std::size_t{y} * box.width + x] =
                        id != 0 ? static_cast<std::uint16_t>(std::min(id + 1, 0xFFFF)) : (rgba[p * 4 + 3] != 0 ? 1 : 0);
                }
            }
            // Only in blue glass: dark glass adds next to nothing, and painted lit panes are to shine.
            const assets::Rgba night = day_light(kDayLengthMs * 78 / 100);
            for (std::size_t c = 0; c < box.cells.size(); ++c) {
                const std::size_t p = (box.y + c / box.width) * std::size_t{w} + box.x + c % box.width;
                const std::uint8_t* glass = &rgba[p * 4];
                if (box.cells[c] < 2 || box.cells[c] == box.glow || box.painted || glass[2] <= glass[0] ||
                    glass[2] < kBlueGlass) {
                    continue;
                }
                if (box.light.empty()) {
                    box.light.resize(box.cells.size() * 3);
                    for (std::size_t k = 0; k < box.light.size(); ++k) {
                        box.light[k] = kPaneLight[k % 3];
                    }
                }
                const std::array<std::uint32_t, 3> shown{glass[0] * std::uint32_t{night.r} / 255,
                                                         glass[1] * std::uint32_t{night.g} / 255,
                                                         glass[2] * std::uint32_t{night.b} / 255};
                for (std::size_t k = 0; k < 3; ++k) {
                    box.light[c * 3 + k] =
                        static_cast<std::uint8_t>(kPaneLight[k] - std::min<std::uint32_t>(kPaneLight[k], shown[k]));
                }
            }
            found[idx].box = std::move(box);
        }
    };
    if (workers > 1 && lit_list.size() >= 8) {
        sim::run_parallel(workers, process);
    } else {
        process();
    }
    if (cancelled()) {
        return;
    }
    std::unordered_map<std::uint32_t, std::uint32_t> windows;  // by sprite
    for (std::size_t idx = 0; idx < lit_list.size(); ++idx) {
        if (found[idx].has_windows) {
            windows[lit_list[idx]] = found[idx].windows;
        }
        if (found[idx].box) {
            m_boxes.push_back(std::move(*found[idx].box));
        }
    }
    std::unordered_set<std::uint32_t> few;
    for (const LitBuilding& b : buildings) {
        std::uint64_t sum = 0;
        for (std::uint32_t k = 0; k < b.count; ++k) {
            const auto it = windows.find(b.first + k);
            sum += it != windows.end() ? it->second : 0U;
        }
        for (std::uint32_t k = 0; sum * b.tiles <= kFewWindows * b.count && k < b.count; ++k) {
            few.insert(b.first + k);
        }
    }
    for (Box& box : m_boxes) {
        box.few = few.contains(box.sprite);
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
        if (box.painted || cell == box.glow) {
            return true;  // the picture shows them all lit
        }
        if (box.drawn && cell == 2) {
            return true;  // the first window, so that no view of the building is all dark
        }
        const std::uint32_t h = mix(box.picture * 2654435761U ^ (cell * 40503U) ^ (variant * 0x9e3779b9U));
        return static_cast<float>(h >> 8U) / static_cast<float>(1U << 24U) <
               (box.few ? kFewLitShare : kLitShare)[variant];
    };
    const std::size_t total = std::size_t{box.width} * box.height;
    rgba.assign(total * 4, 0);
    std::vector<std::uint8_t> is_lit(total, 0);
    std::vector<std::uint8_t> row_lit(box.height, 0);
    bool any_lit = false;
    for (std::uint32_t y = 0; y < box.height; ++y) {
        const std::size_t row = std::size_t{y} * box.width;
        for (std::uint32_t x = 0; x < box.width; ++x) {
            const std::uint16_t cell = box.cells[row + x];
            if (cell >= 2 && lit(cell)) {
                is_lit[row + x] = 1;
                row_lit[y] = 1;
                any_lit = true;
                std::uint8_t* out = &rgba[(row + x) * 4];
                const std::uint8_t* light = box.light.empty() ? kPaneLight.data() : &box.light[(row + x) * 3];
                std::copy_n(light, 3, out);
                out[3] = 255;
            }
        }
    }
    if (!any_lit) {
        return true;
    }
    const std::uint32_t r = m_halo;
    const std::uint32_t max_dist_sq = (r + 1) * (r + 1);
    const float inv_r1 = 1.0F / static_cast<float>(r + 1);
    for (std::uint32_t y = 0; y < box.height; ++y) {
        const std::size_t row = std::size_t{y} * box.width;
        const std::uint32_t ny0 = y > r ? y - r : 0;
        const std::uint32_t ny1 = std::min(y + r, box.height - 1);
        for (std::uint32_t x = 0; x < box.width; ++x) {
            if (box.cells[row + x] != 1) {
                continue;  // transparent, lit pane (already written), or dark pane
            }
            // The wall around a lit pane: a soft glow, fading away from it.
            std::uint32_t nearest = max_dist_sq;  // squared distance
            const std::uint32_t nx0 = x > r ? x - r : 0;
            const std::uint32_t nx1 = std::min(x + r, box.width - 1);
            for (std::uint32_t ny = ny0; ny <= ny1; ++ny) {
                if (row_lit[ny] == 0) {
                    continue;
                }
                const std::uint32_t dy = ny > y ? ny - y : y - ny;
                const std::uint32_t dy2 = dy * dy;
                if (dy2 >= nearest) {
                    continue;
                }
                const std::size_t nrow = std::size_t{ny} * box.width;
                for (std::uint32_t nx = nx0; nx <= nx1; ++nx) {
                    if (is_lit[nrow + nx] != 0) {
                        const std::uint32_t dx = nx > x ? nx - x : x - nx;
                        nearest = std::min(nearest, dx * dx + dy2);
                    }
                }
            }
            if (nearest < max_dist_sq) {
                const float fade = 1.0F - std::sqrt(static_cast<float>(nearest)) * inv_r1;
                if (fade > 0.0F) {
                    std::uint8_t* out = &rgba[(row + x) * 4];
                    out[0] = 255;
                    out[1] = 170;
                    out[2] = 80;
                    out[3] = static_cast<std::uint8_t>(std::lround(kHaloAlpha * fade * fade));
                }
            }
        }
    }
    return true;
}

WindowLightTable WindowLightSource::table(std::uint32_t base) const {
    // Alike for all pictures of an animation, or it would flicker at dusk and dawn.
    std::unordered_set<std::uint32_t> always;
    for (const Box& b : m_boxes) {
        if (b.painted || b.glow != 0) {
            always.insert(b.picture);
        }
    }
    WindowLightTable out;
    for (std::size_t k = 0; k < m_boxes.size(); ++k) {
        const Box& b = m_boxes[k];
        out.emplace(b.sprite,
                    WindowLight{base + static_cast<std::uint32_t>(k) * kWindowVariants, static_cast<std::int32_t>(b.x),
                                static_cast<std::int32_t>(b.y + b.height) - static_cast<std::int32_t>(b.sprite_height),
                                always.contains(b.picture), b.place_x, b.place_y});
    }
    return out;
}

void FireGlowSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = i == 0 ? m_width : 0;
    height = i == 0 ? m_width * 2 / 3 : 0;
}

bool FireGlowSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    size(i, w, h);
    if (w == 0) {
        return false;
    }
    rgba.assign(std::size_t{w} * h * 4, 0);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const float dx = (static_cast<float>(x) + 0.5F) / static_cast<float>(w) * 2.0F - 1.0F;
            const float dy = (static_cast<float>(y) + 0.5F) / static_cast<float>(h) * 2.0F - 1.0F;
            const float fade = 1.0F - std::sqrt(dx * dx + dy * dy);
            if (fade <= 0.0F) {
                continue;
            }
            std::uint8_t* out = &rgba[(std::size_t{y} * w + x) * 4];
            out[0] = 255;
            out[1] = 150;
            out[2] = 60;
            out[3] = static_cast<std::uint8_t>(std::lround(kFireGlowAlpha * fade * fade));
        }
    }
    return true;
}

void window_light_commands(std::span<const DrawCommand> map, const WindowLightTable& table,
                           std::optional<std::uint32_t> fire_glow, const SpriteAtlas& atlas, assets::Rgba light,
                           std::uint8_t glow, Zoom zoom, std::vector<DrawCommand>& out) {
    out.clear();
    if (glow == 0) {
        return;
    }
    // The place on the smallest zoom level's grid: the same at every zoom level.
    const int to_small = 2 - static_cast<int>(zoom);
    const std::uint8_t strength = window_light_strength(glow);
    // What shines, with the index of the command it is drawn after.
    std::vector<std::pair<std::size_t, DrawCommand>> lights;
    for (std::size_t i = 0; i < map.size(); ++i) {
        const DrawCommand& c = map[i];
        if (c.overlay() || c.faded() || (c.mode != DrawCommand::Mode::Normal && c.mode != DrawCommand::Mode::Dimmed)) {
            continue;
        }
        if (c.self_lit != 0) {
            // The sprite again with what the night took from it, so it adds up to its day's colours;
            // against the strength the whole light is drawn with.
            const auto back = [&](std::uint8_t l) {
                return static_cast<std::uint8_t>(std::min<std::uint32_t>(255, (255U - l) * c.self_lit / strength));
            };
            const AtlasRect& r = atlas.rect(c.sprite);
            if (c.self_lit == 255 && fire_glow && !r.empty()) {
                // The glow round the flames' foot, on the building and the ground, brighter and weaker
                // from frame to frame.
                const AtlasRect& g = atlas.rect(*fire_glow);
                DrawCommand around = c;
                around.mode = DrawCommand::Mode::Dimmed;
                around.cut_bottom = 0;
                around.sprite = *fire_glow;
                around.x = c.x + (r.width - g.width) / 2;
                around.y = c.y + g.height / 2;
                const auto flicker = static_cast<std::uint8_t>(200U + mix(c.sprite) % 56U);
                around.tint = assets::Rgba{flicker, flicker, flicker, 255};
                lights.emplace_back(i, around);
            }
            DrawCommand lit = c;
            lit.mode = DrawCommand::Mode::Dimmed;
            lit.tint = assets::Rgba{back(light.r), back(light.g), back(light.b), 255};
            lights.emplace_back(i, lit);
            continue;
        }
        const auto it = table.find(c.sprite);
        if (it == table.end()) {
            continue;
        }
        const std::uint32_t place = mix(static_cast<std::uint32_t>((c.x + it->second.place_x) >> to_small) * 73856093U ^
                                        static_cast<std::uint32_t>((c.y + it->second.place_y) >> to_small) * 19349663U);
        if (!it->second.always && glow < 1 + (place >> 8U) % kLastLit) {
            continue;  // not lit yet in the evening, or out already in the morning
        }
        DrawCommand lit = c;
        lit.mode = DrawCommand::Mode::Normal;
        lit.cut_bottom = 0;
        lit.sprite = it->second.first + place % kWindowVariants;
        lit.x = c.x + it->second.dx;
        lit.y = c.y + it->second.dy;
        lights.emplace_back(i, lit);
    }
    if (lights.empty()) {
        return;
    }
    // The canvas is black: a sprite's black shape matters only over a light drawn before it. A
    // coarse grid over the lights marks where they are.
    constexpr std::int32_t kCell = 8;
    std::int32_t left = INT32_MAX;
    std::int32_t top = INT32_MAX;
    std::int32_t right = INT32_MIN;
    std::int32_t bottom = INT32_MIN;
    for (const auto& [i, c] : lights) {
        const AtlasRect& r = atlas.rect(c.sprite);
        left = std::min(left, c.x);
        top = std::min(top, c.y - r.height);
        right = std::max(right, c.x + r.width);
        bottom = std::max(bottom, c.y);
    }
    const std::int32_t columns = (right - left) / kCell + 1;
    const std::int32_t rows = (bottom - top) / kCell + 1;
    // The lights and the shapes over them lie on different pages of the atlas. In the order of the map
    // almost every one would be a draw call of its own; in layers, a light after the shapes it lies
    // over and a shape after the lights it covers, each layer is drawn at once.
    struct Cell {
        std::uint16_t light = 0;  ///< the layer of the last light here (odd), 0: none
        std::uint16_t shape = 0;  ///< the layer of the last shape here (even)
    };
    std::vector<Cell> lit_cells(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows));
    std::vector<std::pair<std::uint16_t, DrawCommand>> layered;
    // Calls `f` on every cell of the box from (x0, y0) up to, not including, (x1, y1).
    const auto each_cell = [&](std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, auto&& f) {
        if (x1 <= left || y1 <= top || x0 > right || y0 > bottom) {
            return;
        }
        const std::int32_t cx0 = (std::max(x0, left) - left) / kCell;
        const std::int32_t cy0 = (std::max(y0, top) - top) / kCell;
        const std::int32_t cx1 = (std::min(x1 - 1, right) - left) / kCell;
        const std::int32_t cy1 = (std::min(y1 - 1, bottom) - top) / kCell;
        for (std::int32_t cy = cy0; cy <= cy1; ++cy) {
            for (std::int32_t cx = cx0; cx <= cx1; ++cx) {
                f(lit_cells[static_cast<std::size_t>(cy) * static_cast<std::size_t>(columns) +
                            static_cast<std::size_t>(cx)]);
            }
        }
    };
    std::size_t next = 0;
    for (std::size_t i = lights.front().first; i < map.size(); ++i) {
        const DrawCommand& c = map[i];
        // The last season's picture lies over the new one, which hides the same already.
        if (!c.overlay() && !c.faded() && c.mode != DrawCommand::Mode::Shadow) {
            const AtlasRect& r = atlas.rect(c.sprite);
            std::uint16_t light_below = 0;
            if (!r.empty()) {
                each_cell(c.x, c.y - r.height, c.x + r.width, c.y,
                          [&](const Cell& cell) { light_below = std::max(light_below, cell.light); });
            }
            if (light_below != 0) {
                DrawCommand shape = c;
                shape.mode = DrawCommand::Mode::Shadow;
                const bool see_through =
                    c.mode == DrawCommand::Mode::Translucent || c.mode == DrawCommand::Mode::Tinted;
                shape.tint = assets::Rgba{0, 0, 0, see_through ? c.tint.a : std::uint8_t{255}};
                const auto layer = static_cast<std::uint16_t>(light_below + 1);
                layered.emplace_back(layer, shape);
                each_cell(c.x, c.y - r.height, c.x + r.width, c.y,
                          [&](Cell& cell) { cell.shape = std::max(cell.shape, layer); });
            }
        }
        for (; next < lights.size() && lights[next].first == i; ++next) {
            const DrawCommand& l = lights[next].second;
            const AtlasRect& r = atlas.rect(l.sprite);
            std::uint16_t layer = 1;
            each_cell(l.x, l.y - r.height, l.x + r.width, l.y, [&](const Cell& cell) {
                layer = std::max({layer, cell.light, static_cast<std::uint16_t>(cell.shape + 1)});
            });
            each_cell(l.x, l.y - r.height, l.x + r.width, l.y, [&](Cell& cell) { cell.light = layer; });
            layered.emplace_back(layer, l);
        }
    }
    // Black over black is black in any order: the shapes of a layer by page. The lights keep theirs.
    std::stable_sort(layered.begin(), layered.end(), [&](const auto& a, const auto& b) {
        if (a.first != b.first || a.first % 2 != 0) {
            return a.first < b.first;
        }
        return atlas.rect(a.second.sprite).page < atlas.rect(b.second.sprite).page;
    });
    out.reserve(layered.size());
    for (const auto& [layer, c] : layered) {
        out.push_back(c);
    }
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> lit_sprites(const assets::BuildingTable& buildings) {
    // Shared: an unused entry of the game data has the doctor's pictures too.
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) { return lit_at_night(b); }, true);
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> dark_glass_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) {
        return lit_at_night(b) && (b.prod_kind == assets::prod::kMarket || b.prod_kind == assets::prod::kTower ||
                                   b.prod_kind == assets::prod::kWorkshop);
    });
}

std::vector<LitBuilding> lit_buildings(const assets::BuildingTable& buildings) {
    std::vector<LitBuilding> out;
    for (const assets::BuildingType& b : buildings.types()) {
        const std::uint64_t count = assets::building_sprite_count(b);
        if (lit_at_night(b) && count <= 0x10000U) {  // no real building has so many sprites
            LitBuilding& lit = out.emplace_back(LitBuilding{b.gfx, static_cast<std::uint32_t>(count), b.tile_count()});
            for (std::uint32_t r = 0; r < 4 && b.rotate > 0 && !drawn_windows(b.id, 0).empty(); ++r) {
                DrawnWindowPicture& picture = lit.drawn.emplace_back();
                picture.windows = drawn_windows(b.id, r);
                sim::for_each_footprint(b, 0, 0, static_cast<std::uint8_t>(r),
                                        [&](std::int32_t x, std::int32_t y, std::uint32_t k) {
                                            picture.sprites.push_back(TileSprite{b.gfx + r * b.rotate + k, x, y, 0});
                                        });
            }
        }
    }
    return out;
}

RestFrames painted_light_sprites(const assets::BuildingTable& buildings) {
    RestFrames out;
    for (const assets::BuildingType& b : buildings.types()) {
        if (!lit_at_night(b) || b.prod_kind != assets::prod::kWorkshop || b.anim_count < 2 || b.anim_add == 0 ||
            assets::building_sprite_count(b) > 0x10000U) {  // no real workshop has so many sprites
            continue;
        }
        for (std::uint32_t f = 1; f < b.anim_count; ++f) {
            for (std::uint32_t k = 0; k < b.anim_add; ++k) {
                out.emplace(b.gfx + f * b.anim_add + k, b.gfx + k);
            }
        }
    }
    return out;
}

WindowRules dark_glass_rules(WindowRules rules) noexcept {
    rules.blue_glass = false;
    rules.max_gap_area = rules.max_area;
    return rules;
}

}  // namespace o1602::render
