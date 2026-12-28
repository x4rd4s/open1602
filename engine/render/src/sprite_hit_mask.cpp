// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sprite_hit_mask.hpp"

#include <algorithm>
#include <thread>
#include <utility>

#include "o1602/sim/parallel.hpp"

namespace o1602::render {

namespace {

void build_entries(const SpriteAtlas& atlas, std::uint32_t first, std::uint32_t last,
                   const std::vector<SpriteHitMask::Alias>& aliases, const std::atomic<bool>* cancel,
                   std::vector<std::uint64_t>& bits_out, std::vector<std::uint64_t>& starts,
                   std::vector<std::uint16_t>& widths, std::vector<std::uint16_t>& heights) {
    const auto is_aliased = [&](std::uint32_t s) {
        for (const SpriteHitMask::Alias& a : aliases) {
            if (s >= a.first && s - a.first < a.count) {
                return true;
            }
        }
        return false;
    };
    const std::uint32_t n = last - first;
    starts.resize(n);
    widths.assign(n, 0);
    heights.assign(n, 0);
    std::uint64_t total_bits = 0;
    for (std::uint32_t idx = 0; idx < n; ++idx) {
        const std::uint32_t s = first + idx;
        starts[idx] = total_bits;
        if (is_aliased(s)) {
            continue;
        }
        const AtlasRect& r = atlas.rect(s);
        widths[idx] = r.width;
        heights[idx] = r.height;
        total_bits += std::uint64_t{r.width} * r.height;
    }
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        return;
    }
    bits_out.assign(static_cast<std::size_t>((total_bits + 63) / 64), 0);
    if (total_bits == 0) {
        return;
    }
    const std::uint32_t ps = atlas.page_size();
    const auto fill_sprite = [&](std::uint32_t idx) {
        if (widths[idx] == 0 || heights[idx] == 0) {
            return;
        }
        const AtlasRect& r = atlas.rect(first + idx);
        if (r.empty() || r.page >= atlas.pages().size()) {
            return;
        }
        const AtlasPage& page = atlas.pages()[r.page];
        if (page.pixels.empty()) {
            return;
        }
        const std::size_t bytes = page.pixel_bytes();
        std::uint64_t bit = starts[idx];
        for (std::uint32_t y = 0; y < r.height; ++y) {
            const std::uint8_t* src = &page.pixels[((std::size_t{r.y} + y) * ps + r.x) * bytes];
            std::uint32_t x = 0;
            while (x < r.width) {
                const std::size_t word_idx = static_cast<std::size_t>(bit >> 6U);
                const unsigned offset = static_cast<unsigned>(bit & 63U);
                const std::uint32_t chunk = std::min<std::uint32_t>(r.width - x, 64U - offset);
                std::uint64_t word = 0;
                for (std::uint32_t k = 0; k < chunk; ++k) {
                    // the first colour of an indexed page is the transparent one
                    if (src[std::size_t{x + k} * bytes + bytes - 1] != 0) {
                        word |= std::uint64_t{1} << (offset + k);
                    }
                }
                if (word != 0) {
                    bits_out[word_idx] |= word;
                }
                x += chunk;
                bit += chunk;
            }
        }
    };

    const std::size_t workers = std::clamp(std::thread::hardware_concurrency(), 1U, 16U);
    if (workers <= 1 || n < 256 || total_bits < 65536) {
        for (std::uint32_t idx = 0; idx < n; ++idx) {
            if ((idx & 63U) == 0 && cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                return;
            }
            fill_sprite(idx);
        }
        return;
    }

    // Partition sprites by bit offset into W slices; defer the few sprites touching a shared
    // 64-bit boundary word to a brief serial pass so every worker writes strictly disjoint words.
    std::vector<std::uint32_t> lo(workers + 1, n);
    lo[0] = 0;
    for (std::size_t w = 1; w < workers; ++w) {
        const std::uint64_t target = (total_bits * w) / workers;
        const auto it = std::lower_bound(starts.begin(), starts.end(), target);
        lo[w] = static_cast<std::uint32_t>(it - starts.begin());
    }
    std::vector<std::uint32_t> par_lo(workers, 0);
    std::vector<std::uint32_t> par_hi(workers, 0);
    std::vector<std::uint32_t> serial_sprites;
    for (std::size_t w = 0; w < workers; ++w) {
        std::uint32_t a = lo[w];
        std::uint32_t b = lo[w + 1];
        if (w > 0 && a < b && (starts[a] & 63U) != 0) {
            const std::uint64_t left_word = starts[a] >> 6U;
            while (a < b && (starts[a] >> 6U) == left_word) {
                serial_sprites.push_back(a++);
            }
        }
        if (w + 1 < workers && b < n && (starts[b] & 63U) != 0) {
            const std::uint64_t right_word = starts[b] >> 6U;
            while (b > a) {
                const std::uint32_t prev = b - 1;
                const std::uint64_t pix = std::uint64_t{widths[prev]} * heights[prev];
                const std::uint64_t end_word = pix > 0 ? ((starts[prev] + pix - 1) >> 6U) : (starts[prev] >> 6U);
                if (end_word != right_word) {
                    break;
                }
                serial_sprites.push_back(prev);
                --b;
            }
        }
        par_lo[w] = a;
        par_hi[w] = b;
    }

    std::atomic<std::size_t> next_worker{0};
    sim::run_parallel(workers, [&] {
        const std::size_t w = next_worker++;
        for (std::uint32_t idx = par_lo[w]; idx < par_hi[w]; ++idx) {
            if ((idx & 63U) == 0 && cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                return;
            }
            fill_sprite(idx);
        }
    });
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        return;
    }
    for (const std::uint32_t idx : serial_sprites) {
        fill_sprite(idx);
    }
}

}  // namespace

SpriteHitMask SpriteHitMask::build(const SpriteAtlas& atlas, std::uint32_t first, const std::atomic<bool>* cancel) {
    return build_range(atlas, first, static_cast<std::uint32_t>(atlas.sprite_count()), cancel);
}

SpriteHitMask SpriteHitMask::build_range(const SpriteAtlas& atlas, std::uint32_t first, std::uint32_t last,
                                         const std::atomic<bool>* cancel) {
    SpriteHitMask mask;
    const auto count = static_cast<std::uint32_t>(atlas.sprite_count());
    mask.m_first = std::min(first, count);
    const std::uint32_t clamped_last = std::clamp(last, mask.m_first, count);
    std::vector<std::uint64_t> starts;
    std::vector<std::uint16_t> widths;
    std::vector<std::uint16_t> heights;
    build_entries(atlas, mask.m_first, clamped_last, {}, cancel, mask.m_bits, starts, widths, heights);
    mask.m_entries.resize(starts.size());
    for (std::size_t i = 0; i < starts.size(); ++i) {
        mask.m_entries[i] = Entry{starts[i], widths[i], heights[i]};
    }
    return mask;
}

SpriteHitMask SpriteHitMask::build_overlay(std::shared_ptr<const SpriteHitMask> base, const SpriteAtlas& atlas,
                                           std::vector<Alias> aliases, const std::atomic<bool>* cancel) {
    if (!base) {
        return build(atlas, 0, cancel);
    }
    SpriteHitMask mask;
    const auto count = static_cast<std::uint32_t>(atlas.sprite_count());
    mask.m_first = std::min(base->end(), count);
    mask.m_base = std::move(base);
    mask.m_aliases = std::move(aliases);
    std::vector<std::uint64_t> starts;
    std::vector<std::uint16_t> widths;
    std::vector<std::uint16_t> heights;
    build_entries(atlas, mask.m_first, count, mask.m_aliases, cancel, mask.m_bits, starts, widths, heights);
    mask.m_entries.resize(starts.size());
    for (std::size_t i = 0; i < starts.size(); ++i) {
        mask.m_entries[i] = Entry{starts[i], widths[i], heights[i]};
    }
    return mask;
}

bool SpriteHitMask::visible(std::uint32_t sprite, std::int32_t x, std::int32_t y) const noexcept {
    if (x < 0 || y < 0) {
        return false;
    }
    for (const Alias& a : m_aliases) {
        if (sprite >= a.first && sprite - a.first < a.count) {
            const std::uint32_t target = a.target_first + (sprite - a.first) / a.repeat;
            return m_base ? m_base->visible(target, x, y) : visible(target, x, y);
        }
    }
    if (m_base && sprite >= m_base->m_first && sprite - m_base->m_first < m_base->m_entries.size()) {
        return m_base->visible(sprite, x, y);
    }
    if (sprite < m_first || sprite - m_first >= m_entries.size()) {
        return true;
    }
    const Entry& e = m_entries[sprite - m_first];
    if (x >= e.width || y >= e.height) {
        return false;
    }
    const std::uint64_t bit = e.bit + static_cast<std::uint64_t>(y) * e.width + static_cast<std::uint64_t>(x);
    return ((m_bits[static_cast<std::size_t>(bit / 64)] >> (bit % 64)) & 1U) != 0;
}

std::optional<std::array<std::int32_t, 4>> command_bounds(const DrawCommand& command, const SpriteAtlas& atlas) {
    if (command.overlay()) {
        return std::nullopt;
    }
    const AtlasRect& r = atlas.rect(command.sprite);
    const std::int32_t h = r.height - std::min<std::int32_t>(command.cut_bottom, r.height);
    if (r.width == 0 || h <= 0) {
        return std::nullopt;
    }
    return std::array<std::int32_t, 4>{command.x, command.y - r.height, r.width, h};
}

bool command_hit(const DrawCommand& command, const SpriteAtlas& atlas, const SpriteHitMask& mask, std::int32_t x,
                 std::int32_t y) {
    const auto b = command_bounds(command, atlas);
    if (!b || x < (*b)[0] || y < (*b)[1] || x >= (*b)[0] + (*b)[2] || y >= (*b)[1] + (*b)[3]) {
        return false;
    }
    return mask.visible(command.sprite, x - (*b)[0], y - (*b)[1]);
}

}  // namespace o1602::render
