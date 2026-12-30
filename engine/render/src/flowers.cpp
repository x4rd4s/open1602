// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/flowers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "o1602/assets/game_data.hpp"
#include "o1602/render/season_fade.hpp"
#include "o1602/sim/growth.hpp"

namespace o1602::render {

namespace {

/// A flower's colours: lit, in the shade, its heart.
struct Bloom {
    assets::Rgba light;
    assets::Rgba shade;
    assets::Rgba heart;
};
enum Kind : std::size_t {
    kDaisy,
    kButtercup,
    kCrocus,
    kCampion,
    kCornflower,  // spring's in the north
    kHibiscus,
    kBirdOfParadise,
    kOrchid,
    kPlumeria  // the rainy season's in the tropics
};
constexpr std::array<Bloom, 9> kBlooms{{
    {{0xF4, 0xF2, 0xE4, 255}, {0xD8, 0xD8, 0xCC, 255}, {0xE8, 0xC0, 0x30, 255}},
    {{0xFF, 0xE8, 0x50, 255}, {0xF0, 0xC8, 0x18, 255}, {0xB0, 0x88, 0x08, 255}},
    {{0xEC, 0xC4, 0xFF, 255}, {0xC4, 0x8C, 0xF4, 255}, {0x78, 0x40, 0xA8, 255}},
    {{0xFF, 0xB8, 0xD0, 255}, {0xE8, 0x78, 0xA8, 255}, {0xA8, 0x40, 0x70, 255}},
    {{0xB4, 0xC4, 0xFF, 255}, {0x80, 0x94, 0xFF, 255}, {0x3C, 0x48, 0xB8, 255}},
    {{0xFF, 0x50, 0x40, 255}, {0xD0, 0x18, 0x28, 255}, {0xFF, 0xE0, 0x60, 255}},
    {{0xFF, 0xA8, 0x20, 255}, {0xF0, 0x70, 0x10, 255}, {0x40, 0x50, 0xD0, 255}},
    {{0xFF, 0x70, 0xD8, 255}, {0xD0, 0x30, 0xA8, 255}, {0x80, 0x10, 0x70, 255}},
    {{0xFF, 0xFC, 0xF0, 255}, {0xF0, 0xE0, 0xB8, 255}, {0xFF, 0xC8, 0x28, 255}},
}};
constexpr assets::Rgba kStem{0x26, 0x60, 0x08, 255};
constexpr assets::Rgba kGrass{0x3C, 0x8C, 0x0A, 255};

constexpr std::uint32_t kFlowersPerTile = 40;  ///< where they stand most densely, before chance
constexpr float kThin = 0.25F;                 ///< the share of them in the thin picture

struct Flower {
    std::int32_t x = 0;  ///< its foot, from the tile's middle in pixels
    std::int32_t y = 0;
    Kind kind = kDaisy;
    float turn = 0.0F;   ///< when it comes up, 0 (first) .. 1
    bool thin = false;   ///< also in the thin picture
    bool speck = false;  ///< also at the middle zoom level, where all would be too many
};

float smooth(float from, float to, float x) noexcept {
    const float t = std::clamp((x - from) / (to - from), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

/// The flowers in full bloom on the tile of `place`, back to front.
std::vector<Flower> flowers_at(std::uint32_t place, std::int32_t tw, std::int32_t th, bool tropical) {
    const auto tile_x = static_cast<float>(place % kFlowerPeriod);
    const auto tile_y = static_cast<float>(place / kFlowerPeriod);
    std::vector<Flower> out;
    for (std::uint32_t i = 0; i < kFlowersPerTile; ++i) {
        const auto chance = [&](std::uint32_t seed) {
            return grid_noise(static_cast<float>(i), static_cast<float>(place), 4096, seed);
        };
        const float u = chance(51);
        const float v = chance(52);
        // Large meadows of flowers with clumps in them; both patterns repeat with the places.
        const float meadow = grid_noise((tile_x + u) / 4.0F, (tile_y + v) / 4.0F, kFlowerPeriod / 4, 53);
        const float clump = grid_noise((tile_x + u) * 2.0F, (tile_y + v) * 2.0F, kFlowerPeriod * 2, 54);
        const float density = 0.6F * smooth(0.25F, 0.55F, meadow) * (0.3F + 1.1F * smooth(0.3F, 0.7F, clump));
        const float grows = chance(55);
        if (grows >= density) {
            continue;
        }
        const float pick = chance(56);
        Flower f;
        f.x = static_cast<std::int32_t>(std::lround((u - v) * static_cast<float>(tw / 2 - 2)));
        f.y = static_cast<std::int32_t>(std::lround((u + v - 1.0F) * static_cast<float>(th / 2 - 1)));
        f.kind = tropical       ? (pick < 0.35F   ? kHibiscus
                                   : pick < 0.55F ? kBirdOfParadise
                                   : pick < 0.8F  ? kOrchid
                                                  : kPlumeria)
                 : pick < 0.3F  ? kDaisy
                 : pick < 0.5F  ? kButtercup
                 : pick < 0.72F ? kCrocus
                 : pick < 0.88F ? kCampion
                                : kCornflower;
        f.turn = chance(57);
        f.thin = grows < density * kThin;
        f.speck = chance(58) < 0.7F;
        out.push_back(f);
    }
    std::stable_sort(out.begin(), out.end(), [](const Flower& a, const Flower& b) { return a.y < b.y; });
    return out;
}

/// `share` of a flower's colour over the grass: the atlas knows no translucent sprites.
assets::Rgba on_grass(assets::Rgba c, float share) noexcept {
    const auto mix = [share](std::uint8_t grass, std::uint8_t flower) {
        return static_cast<std::uint8_t>(
            std::lround(static_cast<float>(grass) * (1.0F - share) + static_cast<float>(flower) * share));
    };
    return {mix(kGrass.r, c.r), mix(kGrass.g, c.g), mix(kGrass.b, c.b), 255};
}

/// `put(x, y, colour)` for each pixel of a flower, from its foot.
template <typename Put>
void draw_flower(const Flower& f, bool bud, Zoom zoom, const Put& put) {
    const Bloom& c = kBlooms[f.kind];
    if (zoom == Zoom::Small) {
        put(0, 0, on_grass(c.shade, bud ? 0.25F : 0.5F));
        return;
    }
    if (zoom == Zoom::Medium) {
        if (f.speck) {
            put(0, 0, on_grass(f.kind == kDaisy ? c.light : c.shade, bud ? 0.5F : 0.95F));
            if (!bud && f.kind != kButtercup) {
                put(1, 0, on_grass(c.shade, 0.55F));
            }
            put(0, 1, on_grass(kStem, 0.5F));
        }
        return;
    }
    put(0, 0, kStem);
    put(1, 0, on_grass(kStem, 0.5F));
    if (bud) {
        put(0, -1, c.shade);
        return;
    }
    switch (f.kind) {
        case kDaisy:  // petals around a yellow heart
            put(0, -3, c.light);
            put(-1, -2, c.light);
            put(1, -2, c.shade);
            put(0, -1, c.shade);
            put(0, -2, c.heart);
            break;
        case kHibiscus:  // wide open blossoms, larger than the meadow's
        case kPlumeria:
            put(0, -4, c.light);
            put(-1, -3, c.light);
            put(1, -3, c.light);
            put(-1, -2, c.light);
            put(1, -2, c.shade);
            put(0, -1, c.shade);
            put(0, -2, c.shade);
            put(0, -3, c.heart);
            break;
        case kBirdOfParadise:  // a crest to one side over a blue tongue
            put(-1, -4, c.light);
            put(0, -4, c.light);
            put(0, -3, c.shade);
            put(1, -3, c.light);
            put(-1, -2, c.heart);
            put(0, -2, c.shade);
            put(0, -1, kStem);
            break;
        case kOrchid:  // two blossoms on a stem
            put(0, -4, c.light);
            put(1, -4, c.shade);
            put(0, -3, c.heart);
            put(-1, -2, c.light);
            put(0, -2, c.shade);
            put(0, -1, kStem);
            break;
        case kCrocus:  // a slender cup
            put(0, -3, c.light);
            put(0, -2, c.light);
            put(1, -2, c.shade);
            put(0, -1, c.shade);
            break;
        default:
            put(0, -2, c.light);
            put(1, -2, c.shade);
            put(0, -1, c.shade);
            put(1, -1, c.heart);
            break;
    }
}

}  // namespace

FlowerSource::FlowerSource(Zoom zoom, bool changing, bool tropical)
    : m_tropical(tropical), m_pictures(std::size_t{kFlowerPeriod} * kFlowerPeriod * kFlowerPictures) {
    const std::int32_t tw = tile_width(zoom);
    const std::int32_t th = tile_height(zoom);
    // Flowers at the edge of the tile reach a little past it.
    constexpr std::int32_t kMargin = 4;
    const std::int32_t width = tw + 2 * kMargin;
    const std::int32_t height = th + 2 * kMargin;
    std::vector<std::uint8_t> canvas;
    for (std::size_t p = 0; p < m_pictures.size(); ++p) {
        const auto place = static_cast<std::uint32_t>(p / kFlowerPictures);
        const auto step = static_cast<std::uint32_t>(p % kFlowerPictures + 1);
        const bool thin = step > kFlowerSteps;
        if (step < kFlowerSteps && !changing) {
            continue;
        }
        canvas.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0);
        std::int32_t left = width;
        std::int32_t right = -1;
        std::int32_t top = height;
        std::int32_t bottom = -1;
        for (const Flower& f : flowers_at(place, tw, th, tropical)) {
            const auto up = static_cast<std::uint32_t>(f.turn * static_cast<float>(kFlowerSteps)) + 1;
            if (thin ? !f.thin : std::min(up, kFlowerSteps) > step) {
                continue;
            }
            draw_flower(f, step < kFlowerSteps && up == step, zoom,
                        [&](std::int32_t dx, std::int32_t dy, assets::Rgba c) {
                            const std::int32_t x = width / 2 + f.x + dx;
                            const std::int32_t y = height / 2 + f.y + dy;
                            if (x < 0 || x >= width || y < 0 || y >= height) {
                                return;
                            }
                            const std::array<std::uint8_t, 4> rgba{c.r, c.g, c.b, c.a};
                            std::copy(rgba.begin(), rgba.end(),
                                      canvas.begin() + (static_cast<std::ptrdiff_t>(y) * width + x) * 4);
                            left = std::min(left, x);
                            right = std::max(right, x);
                            top = std::min(top, y);
                            bottom = std::max(bottom, y);
                        });
        }
        if (right < 0) {
            continue;
        }
        Picture& picture = m_pictures[p];
        picture.width = static_cast<std::uint32_t>(right - left + 1);
        picture.height = static_cast<std::uint32_t>(bottom - top + 1);
        picture.offset = {static_cast<std::int16_t>(left - kMargin),
                          static_cast<std::int16_t>(bottom + 1 - (height - kMargin))};
        for (std::int32_t y = top; y <= bottom; ++y) {
            const auto row = canvas.begin() + (static_cast<std::ptrdiff_t>(y) * width + left) * 4;
            picture.rgba.insert(picture.rgba.end(), row, row + static_cast<std::ptrdiff_t>(picture.width) * 4);
        }
    }
}

void FlowerSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = m_pictures[i].width;
    height = m_pictures[i].height;
}

bool FlowerSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    rgba = m_pictures[i].rgba;
    return !rgba.empty();
}

FlowerTable FlowerSource::table(std::uint32_t base, Season season) const {
    FlowerTable out;
    out.first = base;
    out.season = season;
    out.tropical = m_tropical;
    for (const Picture& p : m_pictures) {
        out.offsets.push_back(p.offset);
        out.drawn.push_back(p.width != 0);
    }
    return out;
}

bool flowers_grow_on(const assets::BuildingType& building) noexcept {
    return building.kind == assets::kind::kGround && assets::id::is_green_meadow(building.id);
}

bool flowers_grow_beside(const assets::BuildingTable& buildings, const assets::BuildingType& building) noexcept {
    return (building.kind == assets::kind::kForest && sim::crop_ware(buildings, building) == assets::ware::kTree) ||
           building.kind == assets::kind::kRiver || building.kind == assets::kind::kRiverCorner;
}

std::uint32_t flower_step(Season season, float progress, std::uint32_t x, std::uint32_t y, bool tropical) noexcept {
    // The tiles take their steps at different times.
    const float chance = grid_noise(static_cast<float>(x), static_cast<float>(y), 4096, 59);
    const auto steps = [chance](float t) {
        const float at = std::ceil(t * static_cast<float>(kFlowerSteps + 1) - chance);
        return static_cast<std::uint32_t>(std::clamp(at, 0.0F, static_cast<float>(kFlowerSteps)));
    };
    if (tropical) {  // once the grass is mostly green again, until autumn
        constexpr float kGreen = 0.4F;
        return season == Season::Summer   ? (progress <= kGreen ? 0 : steps((progress - kGreen) / (1.0F - kGreen)))
               : season == Season::Autumn ? kFlowerSteps - steps(progress)
                                          : 0;
    }
    if (season == Season::Spring) {
        const float melted = snow_melted_at(x + 0.5, y + 0.5);
        return progress <= melted ? 0 : steps((progress - melted) / (1.0F - melted));
    }
    return season == Season::Summer ? kFlowerSteps - steps(progress) : 0;
}

}  // namespace o1602::render
