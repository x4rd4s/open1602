// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sprite_atlas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <thread>
#include <tuple>

#include "o1602/sim/parallel.hpp"

namespace o1602::render {

using annokit::core::ErrorCode;
using annokit::core::make_error;

annokit::core::Result<SpriteAtlas> SpriteAtlas::build(const assets::SpriteSheet& sheet, const assets::Palette& palette,
                                                      std::uint32_t page_size) {
    const assets::SpriteSheet* sheets[] = {&sheet};
    return build(sheets, palette, page_size);
}

annokit::core::Result<SpriteAtlas> SpriteAtlas::build(std::span<const assets::SpriteSheet* const> sheets,
                                                      const assets::Palette& palette, std::uint32_t page_size) {
    std::vector<SheetSource> sources;
    sources.reserve(sheets.size());
    for (const assets::SpriteSheet* sheet : sheets) {
        sources.emplace_back(*sheet, palette);
    }
    std::vector<const SpriteSource*> pointers;
    for (const SheetSource& s : sources) {
        pointers.push_back(&s);
    }
    return build(std::span<const SpriteSource* const>(pointers), page_size);
}

namespace {

constexpr std::size_t kPaletteSize = 256;
/// Cap palettes per (source, colour_group) so blended seasonal sprites fall back to shared RGBA
/// pages instead of opening hundreds of sparse 4096-wide textures.
constexpr std::size_t kMaxGroupPalettes = 4;

struct PackEntry {
    std::uint32_t index;  ///< global sprite index
    const SpriteSource* source;
    std::uint32_t local;
    std::uint32_t group;  ///< SpriteSource::colour_group
    std::uint32_t width;
    std::uint32_t height;
};

std::uint32_t colour_key(const std::uint8_t* rgb) noexcept {
    return std::uint32_t{rgb[0]} << 16 | std::uint32_t{rgb[1]} << 8 | rgb[2];
}

/// The places of the colours of a palette, by colour: a small open hash table.
class ColourIndex {
public:
    /// The place of an opaque colour, 0 if the palette does not have it.
    [[nodiscard]] std::uint8_t find(std::uint32_t key) const noexcept {
        for (std::size_t slot = hash(key); m_slots[slot] != 0; slot = (slot + 1) % m_slots.size()) {
            if (m_slots[slot] >> 8 == key) {
                return static_cast<std::uint8_t>(m_slots[slot]);
            }
        }
        return 0;
    }

    void add(std::uint32_t key, std::size_t place) noexcept {
        std::size_t slot = hash(key);
        while (m_slots[slot] != 0) {
            slot = (slot + 1) % m_slots.size();
        }
        m_slots[slot] = key << 8 | static_cast<std::uint32_t>(place);
    }

private:
    static std::size_t hash(std::uint32_t key) noexcept { return (key * 2654435761U) >> 22; }

    std::array<std::uint32_t, 1024> m_slots{};  ///< colour << 8 | place (never 0), 0 = free
};

/// The sprite as places in a palette, if all of it is transparent or opaque in one of its colours.
bool to_indices(const ColourIndex& colours, const std::vector<std::uint8_t>& rgba, std::size_t count,
                std::vector<std::uint8_t>& indices) {
    indices.resize(count);
    std::uint32_t last = 0;  // the colour before and its place: neighbours mostly share it
    std::uint8_t last_index = 0;
    for (std::size_t p = 0; p < count; ++p) {
        const std::uint8_t* s = &rgba[p * 4];
        if (s[3] == 0) {
            indices[p] = 0;
            continue;
        }
        if (s[3] != 255) {
            return false;
        }
        const std::uint32_t key = colour_key(s);
        if (key != last || last_index == 0) {
            last = key;
            last_index = colours.find(key);
            if (last_index == 0) {
                return false;
            }
        }
        indices[p] = last_index;
    }
    return true;
}

/// The different colours of a sprite without translucent pixels; false if it has such pixels or
/// more colours than a palette.
bool sprite_colours(const std::vector<std::uint8_t>& rgba, std::size_t count, std::vector<std::uint32_t>& colours) {
    colours.clear();
    ColourIndex seen;
    std::uint32_t last = 0;
    bool any = false;
    for (std::size_t p = 0; p < count; ++p) {
        const std::uint8_t* s = &rgba[p * 4];
        if (s[3] == 0) {
            continue;
        }
        if (s[3] != 255) {
            return false;
        }
        const std::uint32_t key = colour_key(s);
        if (any && key == last) {
            continue;
        }
        last = key;
        any = true;
        if (seen.find(key) == 0) {
            if (colours.size() + 1 >= kPaletteSize) {
                return false;
            }
            seen.add(key, 1);
            colours.push_back(key);
        }
    }
    return true;
}

annokit::core::Status pack_entries(std::vector<AtlasRect>& rects, std::vector<AtlasPage>& pages,
                                   std::vector<std::vector<assets::Rgba>>& palettes_out, std::int32_t& max_width,
                                   std::int32_t& max_height, std::uint32_t page_size, std::vector<PackEntry>& entries,
                                   const std::atomic<bool>* cancel, std::span<const assets::Rgba> indexed_colours) {
    constexpr std::uint32_t kPad = 1;
    const auto fits = [&](const PackEntry& e) { return e.width + kPad <= page_size && e.height + kPad <= page_size; };
    const auto cancelled = [cancel] { return cancel != nullptr && cancel->load(std::memory_order_relaxed); };

    // Tallest first gives dense shelves; ties by width and index keep the order deterministic. The
    // same sprite of several sheets (a season's and the last one's terrain) lies side by side, so
    // drawing one over the other seldom changes the page.
    std::stable_sort(entries.begin(), entries.end(), [](const PackEntry& a, const PackEntry& b) {
        return std::tie(b.height, b.width, a.local) < std::tie(a.height, a.width, b.local);
    });
    for (const PackEntry& e : entries) {
        if (e.width != 0 && e.height != 0 && !fits(e)) {
            return make_error(ErrorCode::OutOfRange,
                              "sprite " + std::to_string(e.index) + " does not fit into an atlas page");
        }
    }
    if (cancelled()) {
        return make_error(ErrorCode::Unsupported, "cancelled");
    }

    const std::size_t first_new_page = pages.size();
    const unsigned workers = std::clamp(std::thread::hardware_concurrency(), 1U, 16U);

    // Fast RGBA path: pre-pack shelves upfront, allocate each page once at its exact final height,
    // and decode + blit directly into disjoint slots in a single parallel pass.
    if (indexed_colours.empty()) {
        std::vector<AtlasRect> planned(entries.size());
        std::size_t cur_page = 0;
        bool open = false;
        std::uint32_t sx = 0;
        std::uint32_t sy = 0;
        std::uint32_t sh = 0;
        const auto open_page = [&] {
            AtlasPage page;
            page.width = page_size;
            page.indexed = false;
            page.palette = 0;
            pages.push_back(std::move(page));
            cur_page = pages.size() - 1;
            open = true;
            sx = 0;
            sy = 0;
            sh = 0;
        };
        for (std::size_t k = 0; k < entries.size(); ++k) {
            const PackEntry& e = entries[k];
            if (e.width == 0 || e.height == 0) {
                continue;
            }
            if (!open) {
                open_page();
            }
            if (sx + e.width + kPad > page_size) {
                sy += sh;
                sx = 0;
                sh = 0;
            }
            if (sy + e.height + kPad > page_size) {
                open_page();
            }
            pages[cur_page].height = std::max(pages[cur_page].height, std::min(page_size, sy + e.height + kPad));
            planned[k] = AtlasRect{static_cast<std::uint16_t>(cur_page), static_cast<std::uint16_t>(sx),
                                   static_cast<std::uint16_t>(sy), static_cast<std::uint16_t>(e.width),
                                   static_cast<std::uint16_t>(e.height)};
            sx += e.width + kPad;
            sh = std::max(sh, e.height + kPad);
        }
        for (std::size_t p = first_new_page; p < pages.size(); ++p) {
            if (cancelled()) {
                return make_error(ErrorCode::Unsupported, "cancelled");
            }
            pages[p].pixels.assign(std::size_t{page_size} * pages[p].height * 4, 0);
        }
        if (!entries.empty()) {
            std::atomic<std::size_t> next{0};
            const auto work = [&] {
                std::vector<std::uint8_t> rgba;
                for (std::size_t k = next++; k < entries.size(); k = next++) {
                    if (cancelled()) {
                        return;
                    }
                    const AtlasRect& r = planned[k];
                    if (r.empty()) {
                        continue;
                    }
                    const PackEntry& e = entries[k];
                    const std::size_t pixels = std::size_t{e.width} * e.height;
                    if (!e.source->pixels(e.local, rgba) || rgba.size() < pixels * 4) {
                        continue;  // corrupt sprite: drawn as missing
                    }
                    AtlasPage& page = pages[r.page];
                    for (std::uint32_t y = 0; y < e.height; ++y) {
                        const std::size_t src = std::size_t{y} * e.width * 4;
                        const std::size_t dst = ((std::size_t{r.y} + y) * page_size + r.x) * 4;
                        std::copy_n(rgba.data() + src, std::size_t{e.width} * 4, page.pixels.data() + dst);
                    }
                    rects[e.index] = r;
                }
            };
            sim::run_parallel(std::min<std::size_t>(workers, entries.size()), work);
        }
        if (cancelled()) {
            return make_error(ErrorCode::Unsupported, "cancelled");
        }
        for (const PackEntry& e : entries) {
            const AtlasRect& r = rects[e.index];
            if (!r.empty()) {
                max_width = std::max(max_width, static_cast<std::int32_t>(r.width));
                max_height = std::max(max_height, static_cast<std::int32_t>(r.height));
            }
        }
        return annokit::core::Ok{};
    }

    // Indexed path: the first palette is complete from the start (reused if already present in
    // `palettes_out`), so decoding threads can look into it; further palettes grow as needed,
    // capped per (source, colour_group) to avoid exploding into hundreds of sparse pages.
    std::vector<ColourIndex> colour_index(palettes_out.size());
    const auto add_colour = [&](std::size_t palette, std::uint32_t key) {
        colour_index[palette].add(key, palettes_out[palette].size());
        palettes_out[palette].push_back(assets::Rgba{static_cast<std::uint8_t>(key >> 16U),
                                                     static_cast<std::uint8_t>(key >> 8U),
                                                     static_cast<std::uint8_t>(key), 255});
    };
    const auto new_palette = [&] {
        palettes_out.push_back({assets::Rgba{0, 0, 0, 0}});
        colour_index.emplace_back();
    };
    if (palettes_out.empty()) {
        new_palette();
        for (const assets::Rgba& c : indexed_colours) {
            const std::uint8_t rgb[] = {c.r, c.g, c.b};
            if (colour_index[0].find(colour_key(rgb)) == 0 && palettes_out[0].size() < kPaletteSize) {
                add_colour(0, colour_key(rgb));
            }
        }
    } else {
        for (std::size_t i = 1; i < palettes_out[0].size(); ++i) {
            const assets::Rgba& c = palettes_out[0][i];
            const std::uint8_t rgb[] = {c.r, c.g, c.b};
            colour_index[0].add(colour_key(rgb), i);
        }
    }

    // The RGBA pages and the indexed pages of each palette fill up side by side, each kind with
    // its own shelves: the RGBA pages' first, then those of the palettes.
    struct Shelves {
        std::size_t page = 0;  ///< the page being filled, if `open`
        bool open = false;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t h = 0;
    };
    std::vector<Shelves> shelves(1 + palettes_out.size());
    const auto new_page = [&](std::size_t kind) {
        AtlasPage page;
        page.width = page_size;
        page.indexed = kind > 0;
        page.palette = static_cast<std::uint16_t>(kind > 0 ? kind - 1 : 0);
        pages.push_back(std::move(page));
        shelves[kind] = Shelves{pages.size() - 1, true, 0, 0, 0};
    };
    // A page is as high as its shelves: its rows come as they are needed.
    const auto grow_page = [&](AtlasPage& page, std::uint32_t height) {
        if (height <= page.height) {
            return;
        }
        const std::size_t row = std::size_t{page_size} * page.pixel_bytes();
        if (page.pixels.capacity() < row * height) {
            page.pixels.reserve(std::min(row * page_size, std::max(row * height, page.pixels.capacity() * 2)));
        }
        page.pixels.resize(row * height, 0);
        page.height = height;
    };
    // The palette after the first one for a sprite with these colours: of those of its colour
    // group the one that lacks the fewest of them and has room for these, else a new one (up to
    // kMaxGroupPalettes per group, after which sprites fall back to RGBA).
    std::vector<std::uint32_t> own_colours;
    std::map<std::pair<const SpriteSource*, std::uint32_t>, std::vector<std::size_t>> group_palettes;
    const auto palette_for = [&](const PackEntry& e,
                                 const std::vector<std::uint32_t>& colours) -> std::optional<std::size_t> {
        std::vector<std::size_t>& palettes = group_palettes[{e.source, e.group}];
        std::size_t best = palettes_out.size();
        std::size_t best_lacking = kPaletteSize;
        for (std::size_t p : palettes) {
            const auto lacking = static_cast<std::size_t>(std::count_if(
                colours.begin(), colours.end(), [&](std::uint32_t key) { return colour_index[p].find(key) == 0; }));
            if (lacking < best_lacking && palettes_out[p].size() + lacking <= kPaletteSize) {
                best = p;
                best_lacking = lacking;
            }
        }
        if (best == palettes_out.size()) {
            if (palettes.size() >= kMaxGroupPalettes) {
                return std::nullopt;
            }
            new_palette();
            shelves.emplace_back();
            palettes.push_back(best);
        }
        for (std::uint32_t key : colours) {
            if (colour_index[best].find(key) == 0) {
                add_colour(best, key);
            }
        }
        return best;
    };

    // The sprites are decoded in parallel, a batch at a time (at most 2048 sprites or 64 MB), and
    // placed one after the other in the order above: the atlas is the same on every machine
    // (FB-25). Sources decode from const data; TintedUnitSource guards its cache.
    constexpr std::size_t kBatchSprites = 2048;
    constexpr std::size_t kBatchBytes = std::size_t{64} << 20;
    std::vector<std::vector<std::uint8_t>> decoded;
    std::vector<std::vector<std::uint8_t>> indices;
    std::vector<std::uint8_t> valid;  ///< 0 corrupt, 1 RGBA in `decoded`, 2 first palette's places in `indices`
    // A season's terrain, and with it the one it is faded with (as many sprites, laid side by side),
    // stay in RGBA: drawn over each other tile by tile, they would change the page every time.
    std::set<std::uint32_t> full_counts;
    for (const PackEntry& e : entries) {
        if (e.local == 0 && e.source->full_colour()) {
            full_counts.insert(e.source->count());
        }
    }
    const auto indexed = [&](const PackEntry& e) { return !full_counts.contains(e.source->count()); };
    const auto decode_batch = [&](std::size_t first, std::size_t count) {
        decoded.resize(std::max(decoded.size(), count));
        indices.resize(decoded.size());
        valid.assign(count, 0);
        std::atomic<std::size_t> next{0};
        const auto work = [&] {
            for (std::size_t j = next++; j < count; j = next++) {
                if (cancelled()) {
                    return;
                }
                const PackEntry& e = entries[first + j];
                if (e.width == 0 || e.height == 0) {
                    continue;
                }
                const std::size_t pixels = std::size_t{e.width} * e.height;
                if (!e.source->pixels(e.local, decoded[j]) || decoded[j].size() < pixels * 4) {
                    continue;
                }
                valid[j] = indexed(e) && to_indices(colour_index[0], decoded[j], pixels, indices[j]) ? 2 : 1;
            }
        };
        sim::run_parallel(std::min<std::size_t>(workers, count), work);
    };

    std::size_t batch_first = 0;
    std::size_t batch_end = 0;
    for (std::size_t k = 0; k < entries.size(); ++k) {
        const PackEntry& e = entries[k];
        if (cancelled()) {
            return make_error(ErrorCode::Unsupported, "cancelled");
        }
        if (e.width == 0 || e.height == 0) {
            continue;
        }
        if (k >= batch_end) {
            batch_first = k;
            batch_end = k;
            std::size_t bytes = 0;
            while (batch_end < entries.size() && batch_end - batch_first < kBatchSprites &&
                   (bytes == 0 || bytes < kBatchBytes)) {
                bytes += std::size_t{entries[batch_end].width} * entries[batch_end].height * 4;
                ++batch_end;
            }
            decode_batch(batch_first, batch_end - batch_first);
        }
        if (valid[k - batch_first] == 0) {
            continue;  // corrupt sprite: drawn as missing
        }
        std::size_t kind = valid[k - batch_first] == 2 ? 1 : 0;
        if (kind == 0 && indexed(e) &&
            sprite_colours(decoded[k - batch_first], std::size_t{e.width} * e.height, own_colours)) {
            if (const auto pal = palette_for(e, own_colours)) {
                kind = 1 + *pal;
                to_indices(colour_index[*pal], decoded[k - batch_first], std::size_t{e.width} * e.height,
                           indices[k - batch_first]);
            }
        }
        const std::vector<std::uint8_t>& pixels = kind > 0 ? indices[k - batch_first] : decoded[k - batch_first];
        if (!shelves[kind].open) {
            new_page(kind);
        }
        if (shelves[kind].x + e.width + kPad > page_size) {  // next shelf
            shelves[kind].y += shelves[kind].h;
            shelves[kind].x = 0;
            shelves[kind].h = 0;
        }
        if (shelves[kind].y + e.height + kPad > page_size) {
            new_page(kind);
        }
        Shelves& s = shelves[kind];
        AtlasPage& page = pages[s.page];
        grow_page(page, std::min(page_size, s.y + e.height + kPad));
        const std::size_t bytes = page.pixel_bytes();
        for (std::uint32_t y = 0; y < e.height; ++y) {
            const std::size_t src = std::size_t{y} * e.width * bytes;
            const std::size_t dst = ((std::size_t{s.y} + y) * page_size + s.x) * bytes;
            std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(src), std::size_t{e.width} * bytes,
                        page.pixels.begin() + static_cast<std::ptrdiff_t>(dst));
        }
        rects[e.index] = AtlasRect{static_cast<std::uint16_t>(s.page), static_cast<std::uint16_t>(s.x),
                                   static_cast<std::uint16_t>(s.y), static_cast<std::uint16_t>(e.width),
                                   static_cast<std::uint16_t>(e.height)};
        max_width = std::max(max_width, static_cast<std::int32_t>(e.width));
        max_height = std::max(max_height, static_cast<std::int32_t>(e.height));
        s.x += e.width + kPad;
        s.h = std::max(s.h, e.height + kPad);
    }
    for (std::size_t p = first_new_page; p < pages.size(); ++p) {
        pages[p].pixels.shrink_to_fit();
    }
    return annokit::core::Ok{};
}

}  // namespace

annokit::core::Result<SpriteAtlas> SpriteAtlas::build(std::span<const SpriteSource* const> sources,
                                                      std::uint32_t page_size, const std::atomic<bool>* cancel,
                                                      std::span<const assets::Rgba> indexed_colours) {
    if (page_size == 0 || page_size > 0xFFFF) {
        return make_error(ErrorCode::OutOfRange, "invalid atlas page size");
    }
    SpriteAtlas atlas;
    atlas.m_page_size = page_size;
    std::vector<PackEntry> entries;
    std::uint32_t total = 0;
    for (const SpriteSource* source : sources) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return make_error(ErrorCode::Unsupported, "cancelled");
        }
        source->prepare(cancel);
        atlas.m_sheet_bases.push_back(total);
        const std::uint32_t n = source->count();
        for (std::uint32_t i = 0; i < n; ++i) {
            PackEntry e{total + i, source, i, source->colour_group(i), 0, 0};
            source->size(i, e.width, e.height);
            entries.push_back(e);
        }
        total += n;
    }
    atlas.m_rects.resize(total);
    if (auto status = pack_entries(atlas.m_rects, atlas.m_pages, atlas.m_palettes, atlas.m_max_width,
                                   atlas.m_max_height, page_size, entries, cancel, indexed_colours);
        !status) {
        return status.error();
    }
    return atlas;
}

annokit::core::Result<SpriteAtlas> SpriteAtlas::build_static(std::uint32_t reserved_sprites,
                                                             std::span<const SpriteSource* const> sources,
                                                             std::uint32_t page_size, const std::atomic<bool>* cancel,
                                                             std::span<const assets::Rgba> indexed_colours) {
    if (page_size == 0 || page_size > 0xFFFF) {
        return make_error(ErrorCode::OutOfRange, "invalid atlas page size");
    }
    SpriteAtlas atlas;
    atlas.m_page_size = page_size;
    atlas.m_sheet_bases.push_back(0);  // slot 0 reserved for the leading seasonal sheet
    std::vector<PackEntry> entries;
    std::uint32_t total = reserved_sprites;
    for (const SpriteSource* source : sources) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return make_error(ErrorCode::Unsupported, "cancelled");
        }
        source->prepare(cancel);
        atlas.m_sheet_bases.push_back(total);
        const std::uint32_t n = source->count();
        for (std::uint32_t i = 0; i < n; ++i) {
            PackEntry e{total + i, source, i, source->colour_group(i), 0, 0};
            source->size(i, e.width, e.height);
            entries.push_back(e);
        }
        total += n;
    }
    atlas.m_rects.resize(total);
    if (auto status = pack_entries(atlas.m_rects, atlas.m_pages, atlas.m_palettes, atlas.m_max_width,
                                   atlas.m_max_height, page_size, entries, cancel, indexed_colours);
        !status) {
        return status.error();
    }
    atlas.m_static_pages = atlas.m_pages.size();
    atlas.m_static_palettes = atlas.m_palettes.size();
    return atlas;
}

SpriteAtlas SpriteAtlas::clone_layout() const {
    SpriteAtlas copy;
    copy.m_rects = m_rects;
    copy.m_pages.reserve(m_pages.size());
    for (const AtlasPage& p : m_pages) {
        copy.m_pages.push_back(AtlasPage{p.width, p.height, p.indexed, p.palette, {}});
    }
    copy.m_palettes = m_palettes;
    copy.m_sheet_bases = m_sheet_bases;
    copy.m_page_size = m_page_size;
    copy.m_max_width = m_max_width;
    copy.m_max_height = m_max_height;
    copy.m_static_pages = m_static_pages;
    copy.m_static_palettes = m_static_palettes;
    return copy;
}

annokit::core::Result<SpriteAtlas> SpriteAtlas::build_overlay(const SpriteAtlas& base, const SpriteSource* leading,
                                                              std::span<const SpriteSource* const> trailing,
                                                              const std::atomic<bool>* cancel,
                                                              std::span<const assets::Rgba> indexed_colours) {
    return build_overlay(base.clone_layout(), leading, trailing, cancel, indexed_colours);
}

annokit::core::Result<SpriteAtlas> SpriteAtlas::build_overlay(SpriteAtlas&& base, const SpriteSource* leading,
                                                              std::span<const SpriteSource* const> trailing,
                                                              const std::atomic<bool>* cancel,
                                                              std::span<const assets::Rgba> indexed_colours) {
    SpriteAtlas atlas = std::move(base);
    if (atlas.m_page_size == 0 || atlas.m_page_size > 0xFFFF) {
        return make_error(ErrorCode::OutOfRange, "invalid atlas page size");
    }
    atlas.m_static_pages = atlas.m_pages.size();
    atlas.m_static_palettes = atlas.m_palettes.size();
    std::vector<PackEntry> entries;
    if (leading != nullptr) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return make_error(ErrorCode::Unsupported, "cancelled");
        }
        leading->prepare(cancel);
        const std::uint32_t n = leading->count();
        if (n > atlas.m_rects.size()) {
            return make_error(ErrorCode::OutOfRange, "leading source exceeds reserved sprite slots");
        }
        for (std::uint32_t i = 0; i < n; ++i) {
            PackEntry e{i, leading, i, leading->colour_group(i), 0, 0};
            leading->size(i, e.width, e.height);
            entries.push_back(e);
        }
    }
    auto total = static_cast<std::uint32_t>(atlas.m_rects.size());
    for (const SpriteSource* source : trailing) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return make_error(ErrorCode::Unsupported, "cancelled");
        }
        source->prepare(cancel);
        atlas.m_sheet_bases.push_back(total);
        const std::uint32_t n = source->count();
        for (std::uint32_t i = 0; i < n; ++i) {
            PackEntry e{total + i, source, i, source->colour_group(i), 0, 0};
            source->size(i, e.width, e.height);
            entries.push_back(e);
        }
        total += n;
    }
    atlas.m_rects.resize(total);
    if (auto status = pack_entries(atlas.m_rects, atlas.m_pages, atlas.m_palettes, atlas.m_max_width,
                                   atlas.m_max_height, atlas.m_page_size, entries, cancel, indexed_colours);
        !status) {
        return status.error();
    }
    return atlas;
}

std::uint32_t SpriteAtlas::append_copies(std::uint32_t first, std::uint32_t count) {
    const auto base = static_cast<std::uint32_t>(m_rects.size());
    m_rects.reserve(m_rects.size() + count);
    for (std::uint32_t i = 0; i < count; ++i) {
        m_rects.push_back(rect(first + i));
    }
    return base;
}

std::uint32_t SpriteAtlas::append_copies(std::uint32_t first, std::uint32_t others, std::uint32_t count) {
    const auto base = static_cast<std::uint32_t>(m_rects.size());
    m_rects.reserve(m_rects.size() + count);
    for (std::uint32_t i = 0; i < count; ++i) {
        m_rects.push_back(rect(rect(first + i).empty() ? others + i : first + i));
    }
    return base;
}

bool SpriteAtlas::same_picture(std::uint32_t a, std::uint32_t b) const {
    const AtlasRect& ra = rect(a);
    const AtlasRect& rb = rect(b);
    if (ra.width != rb.width || ra.height != rb.height) {
        return false;
    }
    if (ra.empty()) {
        return true;
    }
    const AtlasPage& pa = m_pages[ra.page];
    const AtlasPage& pb = m_pages[rb.page];
    const auto row = [](const AtlasPage& page, const AtlasRect& r, std::uint32_t y) {
        return page.pixels.data() + ((std::size_t{r.y} + y) * page.width + r.x) * page.pixel_bytes();
    };
    const auto colour = [this](const AtlasPage& page, const std::uint8_t* row_start, std::uint32_t x) {
        if (page.indexed) {
            const assets::Rgba& c = m_palettes[page.palette][row_start[x]];
            return std::array<std::uint8_t, 4>{c.r, c.g, c.b, c.a};
        }
        const std::uint8_t* p = row_start + std::size_t{x} * 4;
        return std::array<std::uint8_t, 4>{p[0], p[1], p[2], p[3]};
    };
    const bool alike = pa.indexed == pb.indexed && (!pa.indexed || pa.palette == pb.palette);
    for (std::uint32_t y = 0; y < ra.height; ++y) {
        const std::uint8_t* la = row(pa, ra, y);
        const std::uint8_t* lb = row(pb, rb, y);
        if (alike) {
            if (!std::equal(la, la + std::size_t{ra.width} * pa.pixel_bytes(), lb)) {
                return false;
            }
            continue;
        }
        for (std::uint32_t x = 0; x < ra.width; ++x) {
            if (colour(pa, la, x) != colour(pb, lb, x)) {
                return false;
            }
        }
    }
    return true;
}

void SpriteAtlas::drop_pixels(std::size_t pages) noexcept {
    for (std::size_t i = 0; i < std::min(pages, m_pages.size()); ++i) {
        std::vector<std::uint8_t>().swap(m_pages[i].pixels);  // `= {}` would empty it and keep its memory
    }
}

namespace {

/// Translucent tile diamond: width w, height w/2, bounding box left = x, bottom = y. Hatched, only
/// every second pixel (hatch_pixel at the draw list's x + dx, y + dy) is filled.
void fill_diamond(RgbaImage& target, std::int32_t x, std::int32_t y, std::int32_t w, assets::Rgba colour,
                  std::uint8_t alpha, bool hatched = false, std::int32_t dx = 0, std::int32_t dy = 0) {
    const std::int32_t h = w / 2;
    const std::int32_t top = y - h;
    for (std::int32_t row = 0; row < h; ++row) {
        const std::int32_t ty = top + row;
        if (ty < 0 || ty >= static_cast<std::int32_t>(target.height)) {
            continue;
        }
        // Half width at this row: widest in the middle.
        const std::int32_t d = row < h / 2 ? row : h - 1 - row;
        const std::int32_t half = (d + 1) * 2;
        const std::int32_t cx = x + w / 2;
        const std::int32_t x0 = std::max(0, cx - half);
        const std::int32_t x1 = std::min(static_cast<std::int32_t>(target.width), cx + half);
        for (std::int32_t tx = x0; tx < x1; ++tx) {
            if (hatched && !hatch_pixel(tx + dx, ty + dy)) {
                continue;
            }
            std::uint8_t* p =
                &target.pixels[(static_cast<std::size_t>(ty) * target.width + static_cast<std::size_t>(tx)) * 4];
            p[0] = static_cast<std::uint8_t>((p[0] * (255 - alpha) + colour.r * alpha) / 255);
            p[1] = static_cast<std::uint8_t>((p[1] * (255 - alpha) + colour.g * alpha) / 255);
            p[2] = static_cast<std::uint8_t>((p[2] * (255 - alpha) + colour.b * alpha) / 255);
        }
    }
}

}  // namespace

void blit_draw_list(const std::vector<DrawCommand>& commands, const SpriteAtlas& atlas, RgbaImage& target,
                    std::int32_t origin_x, std::int32_t origin_y) {
    const auto tw = static_cast<std::int32_t>(target.width);
    const auto th = static_cast<std::int32_t>(target.height);
    const std::uint32_t ps = atlas.page_size();
    for (const DrawCommand& c : commands) {
        if (c.sprite == DrawCommand::kOverlayDiamond) {
            fill_diamond(target, c.x - origin_x, c.y - origin_y, c.tint_size, c.tint, c.tint.a);
            continue;
        }
        if (c.sprite == DrawCommand::kOverlayHatch) {
            fill_diamond(target, c.x - origin_x, c.y - origin_y, c.tint_size, c.tint, c.tint.a, true, origin_x,
                         origin_y);
            continue;
        }
        if (c.sprite == DrawCommand::kOverlayOutline) {
            for_each_outline_step(c, [&](std::int32_t x, std::int32_t y) {
                const std::int32_t left = c.x - origin_x + x;
                const std::int32_t top = c.y - origin_y + y;
                for (std::int32_t ty = std::max(0, top); ty < std::min(th, top + outline_step_height(c)); ++ty) {
                    for (std::int32_t tx = std::max(0, left); tx < std::min(tw, left + 2); ++tx) {
                        std::uint8_t* p =
                            &target
                                 .pixels[(static_cast<std::size_t>(ty) * target.width + static_cast<std::size_t>(tx)) *
                                         4];
                        const std::uint32_t a = c.tint.a;
                        p[0] = static_cast<std::uint8_t>((c.tint.r * a + p[0] * (255 - a)) / 255);
                        p[1] = static_cast<std::uint8_t>((c.tint.g * a + p[1] * (255 - a)) / 255);
                        p[2] = static_cast<std::uint8_t>((c.tint.b * a + p[2] * (255 - a)) / 255);
                    }
                }
            });
            continue;
        }
        const AtlasRect& r = atlas.rect(c.sprite);
        if (r.empty()) {
            continue;
        }
        const std::int32_t left = c.x - origin_x;
        const std::int32_t top = c.y - r.height - origin_y;
        const std::int32_t x0 = std::max(0, -left);
        const std::int32_t y0 = std::max(0, -top);
        const std::int32_t x1 = std::min<std::int32_t>(r.width, tw - left);
        const std::int32_t y1 =
            std::min<std::int32_t>(r.height - std::min<std::int32_t>(c.cut_bottom, r.height), th - top);
        const AtlasPage& page = atlas.pages()[r.page];
        if (page.pixels.empty()) {
            continue;  // pixels were dropped
        }
        const std::size_t bytes = page.pixel_bytes();
        const bool shadow = c.mode == DrawCommand::Mode::Shadow;
        const bool translucent = c.mode == DrawCommand::Mode::Translucent;
        const bool dimmed = c.mode == DrawCommand::Mode::Dimmed;
        const bool tinted = c.mode == DrawCommand::Mode::Tinted;
        const bool checkered = c.mode == DrawCommand::Mode::Checkered;
        const bool checker_only = c.mode == DrawCommand::Mode::CheckerOnly;
        const bool shaded = c.shaded();
        const bool faded = c.faded();
        const std::uint32_t alpha = c.tint.a;
        for (std::int32_t y = y0; y < y1; ++y) {
            const std::uint8_t* src =
                &page.pixels[((std::size_t{r.y} + static_cast<std::size_t>(y)) * ps + r.x) * bytes];
            std::uint8_t* dst = &target.pixels[(static_cast<std::size_t>(top + y) * target.width) * 4];
            for (std::int32_t x = x0; x < x1; ++x) {
                const std::uint8_t* s = src + static_cast<std::size_t>(x) * bytes;
                std::array<std::uint8_t, 4> texel{};
                if (page.indexed) {
                    const assets::Rgba& colour = atlas.palettes()[page.palette][*s];
                    texel = {colour.r, colour.g, colour.b, colour.a};
                    s = texel.data();
                }
                if (s[3] == 0) {
                    continue;
                }
                if (checker_only) {
                    if (hatch_pixel(c.x + x, c.y - r.height + y)) {
                        std::uint8_t* d = dst + static_cast<std::size_t>(left + x) * 4;
                        d[0] = c.tint.r;
                        d[1] = c.tint.g;
                        d[2] = c.tint.b;
                        d[3] = s[3];
                    }
                    continue;
                }
                std::array<std::uint8_t, 4> lit{};
                std::uint32_t cover = 255;
                if (faded) {
                    const double u = (x + 0.5) / r.width;
                    const double v = (y + 0.5) / r.height;
                    cover = static_cast<std::uint32_t>(std::lround((c.fade[0] * (1.0 - u) + c.fade[1] * u) * (1.0 - v) +
                                                                   (c.fade[2] * (1.0 - u) + c.fade[3] * u) * v));
                }
                if (shaded) {
                    // The veil's shade, bilinear on the diamond whose corners are the middles of
                    // the sides: s from the left corner to the right, t from the bottom to the top.
                    const double u = r.width > 1 ? static_cast<double>(x) / (r.width - 1) : 0.5;
                    const double v = r.height > 1 ? static_cast<double>(y) / (r.height - 1) : 0.5;
                    const double ds = std::clamp(u + v - 0.5, 0.0, 1.0);
                    const double dt = std::clamp(u - v + 0.5, 0.0, 1.0);
                    const double fd = c.shade[3] * (1.0 - ds) * (1.0 - dt) + c.shade[0] * (1.0 - ds) * dt +
                                      c.shade[1] * ds * dt + c.shade[2] * ds * (1.0 - dt);
                    const auto f = static_cast<std::int32_t>(std::lround(fd));
                    for (std::size_t k = 0; k < 3; ++k) {
                        lit[k] = static_cast<std::uint8_t>(s[k] * f / 255);
                    }
                    lit[3] = s[3];
                    s = lit.data();
                }
                std::uint8_t* d = dst + static_cast<std::size_t>(left + x) * 4;
                if (faded) {
                    const std::array<std::uint32_t, 3> t =
                        dimmed ? std::array<std::uint32_t, 3>{c.tint.r, c.tint.g, c.tint.b}
                               : std::array<std::uint32_t, 3>{255, 255, 255};
                    for (std::size_t k = 0; k < 3; ++k) {
                        d[k] = static_cast<std::uint8_t>((d[k] * (255 - cover) + s[k] * t[k] / 255 * cover) / 255);
                    }
                } else if (shadow) {
                    d[0] = static_cast<std::uint8_t>((d[0] * (255 - alpha) + c.tint.r * alpha) / 255);
                    d[1] = static_cast<std::uint8_t>((d[1] * (255 - alpha) + c.tint.g * alpha) / 255);
                    d[2] = static_cast<std::uint8_t>((d[2] * (255 - alpha) + c.tint.b * alpha) / 255);
                } else if (translucent) {
                    for (int k = 0; k < 3; ++k) {
                        d[k] = static_cast<std::uint8_t>((d[k] * (255 - alpha) + s[k] * alpha) / 255);
                    }
                } else if (tinted) {
                    const std::array<std::uint32_t, 3> t{c.tint.r, c.tint.g, c.tint.b};
                    for (std::size_t k = 0; k < 3; ++k) {
                        const std::uint32_t coloured = s[k] * t[k] / 255;
                        d[k] = static_cast<std::uint8_t>((d[k] * (255 - alpha) + coloured * alpha) / 255);
                    }
                } else if (dimmed) {
                    d[0] = static_cast<std::uint8_t>(s[0] * c.tint.r / 255);
                    d[1] = static_cast<std::uint8_t>(s[1] * c.tint.g / 255);
                    d[2] = static_cast<std::uint8_t>(s[2] * c.tint.b / 255);
                    d[3] = s[3];
                } else if (checkered && hatch_pixel(c.x + x, c.y - r.height + y)) {
                    d[0] = c.tint.r;
                    d[1] = c.tint.g;
                    d[2] = c.tint.b;
                    d[3] = s[3];
                } else {
                    std::copy_n(s, 4, d);
                }
            }
        }
    }
}

}  // namespace o1602::render
