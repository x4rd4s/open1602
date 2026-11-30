// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai_stage.hpp"

#include <limits>

#include "o1602/assets/game_data.hpp"
#include "o1602/sim/houses.hpp"

namespace o1602::sim::ai {

std::uint32_t NextStage::missing() const noexcept {
    if (top) {
        return 0;
    }
    const bool fed = food >= assets::kFullSupply;
    const bool content = satisfaction >= assets::kFullSupply;
    return (full == 0 ? 1U : 0U) + (fed ? 0U : 1U) + (content ? 0U : 1U) + (services ? 0U : 1U) + (lock ? 1U : 0U) +
           (materials ? 0U : 1U);
}

NextStage next_stage(std::span<const House> houses, const assets::BuildingTable& buildings, const City& city,
                     std::optional<std::uint8_t> from) {
    NextStage s;
    const auto& classes = buildings.resident_classes();
    for (std::size_t k = city.inhabitants.size(); k-- > 0;) {
        if (city.inhabitants[k] != 0) {
            s.cls = static_cast<std::uint8_t>(k);
            break;
        }
    }
    if (from && *from < classes.size()) {
        s.cls = *from;
    }
    const auto next = static_cast<std::uint8_t>(s.cls + 1);
    s.top = next >= classes.size();
    s.food = city.food_ratio;
    s.lock = city.material_lock;
    if (s.top) {
        return s;
    }
    s.satisfaction = next < city.satisfaction.size() ? city.satisfaction[next] : 0;
    const assets::BuildingType* target = buildings.first_house(next);
    s.materials = target != nullptr && materials_available(city, buildings, *target);
    const std::span<const assets::ServiceBits> needs = class_needs(buildings, next);
    s.reached.assign(needs.size(), 0);
    unsigned fewest = std::numeric_limits<unsigned>::max();
    for (const House& h : houses) {
        if (h.island != city.island || h.city != city.index || h.resident_class != s.cls) {
            continue;
        }
        ++s.houses;
        if (h.inhabitants() >= classes[s.cls].max_per_house) {
            ++s.full;
            s.services = s.services || has_services(h, buildings, next);
            const assets::ServiceBits have = h.services | (h.market ? assets::public_building::kMarket : 0U);
            assets::ServiceBits lacks = 0;
            unsigned unmet = 0;
            for (std::size_t i = 0; i < needs.size(); ++i) {
                const assets::ServiceBits any = needs[i];
                if (any == 0 || (have & any) != 0) {
                    ++s.reached[i];
                } else {
                    lacks |= any;
                    ++unmet;
                }
            }
            if (unmet < fewest) {
                fewest = unmet;
                s.lacks = lacks;
            }
        }
    }
    return s;
}

}  // namespace o1602::sim::ai
