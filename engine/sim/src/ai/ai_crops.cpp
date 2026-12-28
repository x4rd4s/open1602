// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai_crops.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "ai_tables.hpp"

namespace o1602::sim::ai {

namespace {

/// Makes a good and is one a player can have: the natives' workshops take tobacco straight from the field.
bool works(const assets::BuildingType& b) {
    return b.id != 0 && !b.native && b.ware != 0 && b.interval != 0 && b.produce_amount != 0 &&
           b.prod_kind != prod::kRipe;
}

/// A class of inhabitants of `table` asks for `ware`.
bool asked_for(const assets::BuildingTable& table, std::uint8_t ware) {
    return std::ranges::any_of(table.resident_classes(), [&](const assets::ResidentClass& c) {
        return std::ranges::any_of(c.needs, [&](const assets::ResidentClass::Need& n) { return n.ware == ware; });
    });
}

/// The first building of `table` that works `raw` up into a good a class asks for, else the first that
/// works it up at all; nullptr for none.
const assets::BuildingType* worked_by(const assets::BuildingTable& table, std::uint8_t raw) {
    const assets::BuildingType* first = nullptr;
    for (const assets::BuildingType& b : table.types()) {
        if (!works(b) || b.raw_ware != raw) {
            continue;
        }
        if (asked_for(table, b.ware)) {
            return &b;
        }
        first = first == nullptr ? &b : first;
    }
    return first;
}

}  // namespace

std::vector<Crop> crops_of(const assets::BuildingTable& table) {
    static constexpr auto kFields =
        std::to_array<std::pair<std::uint8_t, std::uint8_t>>({{ware::kSpiceField, kSlotSpices},
                                                              {ware::kTobaccoField, kSlotTobacco},
                                                              {ware::kWineField, kSlotWine},
                                                              {ware::kCocoaField, kSlotCocoa},
                                                              {ware::kCottonField, kSlotCotton},
                                                              {ware::kSugarField, kSlotSugar}});
    std::vector<Crop> out;
    for (const auto& [field, slot] : kFields) {
        Crop crop{field, slot, 0, 0, false};
        if (const assets::BuildingType* farm = worked_by(table, field)) {
            crop.harvest = farm->ware;
            crop.good = farm->ware;
            crop.only_source = std::ranges::none_of(table.types(), [&](const assets::BuildingType& b) {
                return works(b) && b.ware == crop.harvest && b.raw_ware == ware::kGrass;
            });
            if (const assets::BuildingType* shop =
                    asked_for(table, crop.harvest) ? nullptr : worked_by(table, crop.harvest)) {
                crop.good = shop->ware;
            }
        }
        out.push_back(crop);
    }
    return out;
}

std::vector<CropGood> crop_goods(const std::vector<Crop>& crops) {
    static constexpr std::array kOrder{ware::kWineField,  ware::kSugarField, ware::kTobaccoField,
                                       ware::kSpiceField, ware::kCocoaField, ware::kCottonField};
    std::vector<CropGood> out;
    for (const std::uint8_t field : kOrder) {
        const auto crop = std::ranges::find(crops, field, &Crop::field);
        if (crop == crops.end() || crop->good == 0 || !crop->only_source) {
            continue;
        }
        const auto known = std::ranges::find(out, crop->good, &CropGood::good);
        if (known != out.end()) {
            known->fields.push_back(field);
        } else {
            out.push_back({crop->good, {field}});
        }
    }
    return out;
}

}  // namespace o1602::sim::ai
