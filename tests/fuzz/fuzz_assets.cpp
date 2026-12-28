// SPDX-License-Identifier: GPL-3.0-or-later
// The files of an installation, a package or a download from elsewhere. The first byte chooses the reader.

#include <cstdint>
#include <span>
#include <string_view>

#include "annokit/core/data_file.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/chunk_file.hpp"
#include "o1602/assets/cod_parser.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/history_texts.hpp"
#include "o1602/assets/island.hpp"
#include "o1602/assets/rda_archive.hpp"
#include "o1602/assets/savegame.hpp"
#include "o1602/assets/scenario.hpp"

using namespace o1602;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    const std::span bytes(data + 1, size - 1);
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    switch (data[0] % 5) {
        case 0:  // .scp, .szs, .gam
            if (const auto file = assets::ChunkFile::from_bytes({bytes.begin(), bytes.end()})) {
                (void)assets::load_islands(*file);
                (void)assets::load_game_state(*file);
                (void)assets::load_missions(*file);
                (void)assets::load_traders(*file);
                (void)assets::load_players(*file);
                (void)assets::load_ships(*file);
                (void)assets::load_scenario_plan(*file);
            }
            break;
        case 1: {  // .cod, decoded
            const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"FIGUR", 1}};
            const auto document = assets::cod::parse(text, types);
            (void)assets::BuildingTable::from_cod(document);
            (void)assets::FigureTable::from_cod(document);
            break;
        }
        case 2:
            (void)assets::RdaArchive::from_bytes({bytes.begin(), bytes.end()});
            break;
        case 3:
            (void)assets::HistoryTexts::parse(text);
            break;
        default:  // a package's .toml
            (void)annokit::core::parse_data_file(text);
            break;
    }
    return 0;
}
