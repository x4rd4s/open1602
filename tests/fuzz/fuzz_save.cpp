// SPDX-License-Identifier: GPL-3.0-or-later
// Open1602's own savegames (sim::read_game): the header is made to fit whatever the fuzzer did to
// the sections, so that the changes reach their readers and not only the checksum.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "annokit/core/compress.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod_parser.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/validate.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::size_t kHeader = 32;
constexpr std::size_t kMostUnpacked = std::size_t{1} << 20U;

/// The three buildings of the savegames in tests/unit/saves, the corpus to start with.
assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "  @Nummer: 1\n  Id: 20401\n  Kind: 1\n  Gfx: 1\n  Size: 1, 1\n"
        "  @Nummer: 2\n  Id: 20501\n  Kind: 14\n  Gfx: 10\n  Size: 2, 2\n"
        "EndObj\n",
        types);
    return assets::BuildingTable::from_cod(doc).value();
}

void put(annokit::core::Bytes& file, std::size_t at, std::uint64_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) {
        file[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

}  // namespace

extern "C" std::size_t LLVMFuzzerMutate(std::uint8_t* data, std::size_t size, std::size_t max_size);

/// A packed savegame of the corpus is unpacked once, so that what the fuzzer keeps are the sections.
extern "C" std::size_t LLVMFuzzerCustomMutator(std::uint8_t* data, std::size_t size, std::size_t max_size,
                                               unsigned /*seed*/) {
    if (size > kHeader && (data[10] & 1U) != 0) {
        std::uint64_t unpacked = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            unpacked |= std::uint64_t{data[16 + i]} << (8 * i);
        }
        if (unpacked <= max_size - kHeader) {
            const auto body = annokit::core::zlib_inflate(std::span(data + kHeader, size - kHeader),
                                                          static_cast<std::size_t>(unpacked));
            if (body) {
                std::ranges::copy(*body, data + kHeader);
                data[10] = 0;
                size = kHeader + body->size();
            }
        }
    }
    if (size <= kHeader) {
        return LLVMFuzzerMutate(data, size, max_size);
    }
    return kHeader + LLVMFuzzerMutate(data + kHeader, size - kHeader, max_size - kHeader);
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const assets::BuildingTable buildings = make_buildings();
    static const assets::FigureTable figures;
    if (size > kMostUnpacked) {
        return 0;
    }
    annokit::core::Bytes file(data, data + size);
    if (size > kHeader && (file[10] & 1U) == 0) {
        const auto body = std::span<const std::uint8_t>(file).subspan(kHeader);
        put(file, 16, body.size(), 8);
        put(file, 24, annokit::core::crc32(body), 4);
        put(file, 28, body.size(), 4);
    }
    auto world = sim::read_game(file, buildings, nullptr, &figures);
    if (!world) {
        return 0;
    }
    // What loads holds together and runs.
    if (!sim::validate(*world).ok()) {
        std::abort();
    }
    sim::Simulation simulation(*world, buildings, figures);
    for (int i = 0; i < 20; ++i) {
        simulation.tick();
    }
    return 0;
}
