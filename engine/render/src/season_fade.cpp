// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/season_fade.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace o1602::render {

namespace {

/// The patches repeat every so many tiles.
constexpr std::int64_t kPatchPeriod = 128;

float ramp(float progress, float begin, float length) noexcept {
    return std::clamp((progress - begin) / length, 0.0F, 1.0F);
}

/// When the patches reach each corner of the tiles, 0 (first) .. 1: large patches with a ragged edge.
const std::vector<float>& patch_table() {
    static const std::vector<float> table = [] {
        std::vector<float> t;
        t.reserve(static_cast<std::size_t>(kPatchPeriod * kPatchPeriod));
        for (std::int64_t y = 0; y < kPatchPeriod; ++y) {
            for (std::int64_t x = 0; x < kPatchPeriod; ++x) {
                const auto fx = static_cast<float>(x);
                const auto fy = static_cast<float>(y);
                const float n = 0.65F * grid_noise(fx / 8.0F, fy / 8.0F, kPatchPeriod / 8, 11) +
                                0.35F * grid_noise(fx / 4.0F, fy / 4.0F, kPatchPeriod / 4, 12);
                t.push_back(std::clamp((n - 0.2F) / 0.6F, 0.0F, 1.0F));
            }
        }
        return t;
    }();
    return table;
}

float patch_at(double x, double y) noexcept {
    const std::vector<float>& table = patch_table();
    const double fx = std::floor(x);
    const double fy = std::floor(y);
    const auto at = [&](std::int64_t cx, std::int64_t cy) {  // the period is a power of two
        return table[static_cast<std::size_t>((cy & (kPatchPeriod - 1)) * kPatchPeriod + (cx & (kPatchPeriod - 1)))];
    };
    const auto cx = static_cast<std::int64_t>(fx);
    const auto cy = static_cast<std::int64_t>(fy);
    const auto tx = static_cast<float>(x - fx);
    const auto ty = static_cast<float>(y - fy);
    const float top = at(cx, cy) + (at(cx + 1, cy) - at(cx, cy)) * tx;
    const float bottom = at(cx, cy + 1) + (at(cx + 1, cy + 1) - at(cx, cy + 1)) * tx;
    return top + (bottom - top) * ty;
}

/// A number 0 .. 1 of the tile's own.
float tile_chance(double x, double y) noexcept {
    return grid_noise(static_cast<float>(std::floor(x)), static_cast<float>(std::floor(y)), 4096, 13);
}

/// World pixels of a view -> continuous world tiles.
class ToWorld {
public:
    explicit ToWorld(const WorldView& view) noexcept
        : m_rotation(view.rotation & 3U),
          m_width(view.world_width),
          m_height(view.world_height),
          m_half_width(tile_width(view.zoom) / 2.0),
          m_half_height(tile_height(view.zoom) / 2.0) {}

    [[nodiscard]] std::pair<double, double> operator()(double px, double py) const noexcept {
        const double across = px / m_half_width - ((m_rotation & 1U) != 0 ? m_width : m_height);
        const double down = py / m_half_height;
        const double fx = (down + across) / 2.0;
        const double fy = (down - across) / 2.0;
        switch (m_rotation) {
            case 1:
                return {fy, m_height - fx};
            case 2:
                return {m_width - fx, m_height - fy};
            case 3:
                return {m_width - fy, fx};
            default:
                return {fx, fy};
        }
    }

private:
    unsigned m_rotation;
    double m_width;
    double m_height;
    double m_half_width;
    double m_half_height;
};

}  // namespace

float season_progress(std::uint64_t game_time_ms) noexcept {
    const std::uint64_t since = game_time_ms % kSeasonLengthMs;
    if (game_time_ms < kSeasonLengthMs || since >= kSeasonChangeMs) {
        return 1.0F;
    }
    return static_cast<float>(since) / static_cast<float>(kSeasonChangeMs);
}

std::vector<SeasonTurn> season_turns(Season to, std::uint32_t count,
                                     std::span<const std::pair<std::uint32_t, std::uint32_t>> sea,
                                     std::span<const std::pair<std::uint32_t, std::uint32_t>> forest,
                                     std::span<const std::uint8_t> autumn_tones) {
    const bool snow = to == Season::Winter || to == Season::Spring;
    std::vector<SeasonTurn> turns(count, snow ? SeasonTurn::Patches : SeasonTurn::Even);
    const auto mark = [&](std::span<const std::pair<std::uint32_t, std::uint32_t>> ranges, SeasonTurn turn) {
        for (const auto& [first, n] : ranges) {
            const auto begin = std::min(first, count);
            std::fill_n(turns.begin() + begin, std::min(n, count - begin), turn);
        }
    };
    if (snow) {
        mark(forest, SeasonTurn::Forest);
        mark(sea, SeasonTurn::Even);
    } else if (to == Season::Autumn) {
        for (std::size_t i = 0; i < std::min(turns.size(), autumn_tones.size()); ++i) {
            switch (static_cast<LeafTone>(autumn_tones[i])) {
                case LeafTone::Yellow:
                    turns[i] = SeasonTurn::Yellow;
                    break;
                case LeafTone::Golden:
                    turns[i] = SeasonTurn::Golden;
                    break;
                case LeafTone::Red:
                    turns[i] = SeasonTurn::Red;
                    break;
                case LeafTone::Brown:
                    turns[i] = SeasonTurn::Brown;
                    break;
                case LeafTone::Green:
                    break;
            }
        }
    }
    return turns;
}

float season_share(SeasonTurn turn, float progress, double x, double y) noexcept {
    // Every way begins at 0 and is done by 1.
    const auto tree = [&](float begin) { return ramp(progress, begin + 0.35F * tile_chance(x, y), 0.2F); };
    switch (turn) {
        case SeasonTurn::Patches:
            return ramp(progress, 0.6F * patch_at(x, y), 0.3F);
        case SeasonTurn::Forest:
            return ramp(progress, 0.05F + 0.55F * patch_at(x, y) + 0.08F * tile_chance(x, y), 0.3F);
        case SeasonTurn::Yellow:
            return tree(0.0F);
        case SeasonTurn::Golden:
            return tree(0.15F);
        case SeasonTurn::Red:
            return tree(0.3F);
        case SeasonTurn::Brown:
            return tree(0.45F);
        case SeasonTurn::Even:
            break;
    }
    return std::clamp(progress, 0.0F, 1.0F);
}

void season_fade_commands(std::vector<DrawCommand>& commands, const SeasonFade& fade, float progress,
                          const SpriteAtlas& atlas, const WorldView& view, std::vector<DrawCommand>& scratch,
                          bool blend) {
    if (fade.previous.empty() || progress >= 1.0F) {
        return;
    }
    const ToWorld to_world(view);
    const std::int32_t tw = tile_width(view.zoom);
    const std::int32_t land = 20 * tw / 64;  // how far the land is drawn above its place
    const auto opacity = [&](SeasonTurn turn, double px, double py) {
        const auto [x, y] = to_world(px, py);
        return static_cast<std::uint8_t>(std::lround(255.0F * (1.0F - season_share(turn, progress, x, y))));
    };
    scratch.clear();
    scratch.reserve(commands.size() * 2);
    for (const DrawCommand& c : commands) {
        scratch.push_back(c);
        const std::uint32_t previous = c.overlay() ? SeasonFade::kNone : fade.previous_of(c.sprite);
        if (previous == SeasonFade::kNone) {
            continue;
        }
        const AtlasRect& r = atlas.rect(c.sprite);
        const SeasonTurn turn = fade.turns[c.sprite];
        std::array<std::uint8_t, 4> old{};
        if (turn == SeasonTurn::Patches && blend) {
            // Neighbouring sprites share the pattern, so it runs on from one to the next.
            const std::int32_t right = c.x + r.width;
            const std::int32_t top = c.y - r.height;
            old = {opacity(turn, c.x, top), opacity(turn, right, top), opacity(turn, c.x, c.y),
                   opacity(turn, right, c.y)};
        } else {
            // A tree turns as a whole, in the time of its tile (its middle).
            old.fill(opacity(turn, c.x + r.width / 2.0, c.y + land - tw / 4.0));
        }
        const auto [least, most] = std::minmax_element(old.begin(), old.end());
        if (*most == 0) {
            continue;
        }
        const bool plain = blend && (c.mode == DrawCommand::Mode::Normal || c.mode == DrawCommand::Mode::Dimmed);
        if (*least == 255 || !plain) {
            // Not turned yet; previews and blueprints, see-through themselves, take one of the two.
            if (*least >= 128) {
                scratch.back().sprite = previous;
            }
            continue;
        }
        DrawCommand over = c;
        over.sprite = previous;
        over.fade = old;
        scratch.push_back(over);
    }
    commands.swap(scratch);
}

}  // namespace o1602::render
