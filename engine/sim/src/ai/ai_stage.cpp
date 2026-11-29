// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai_stage.hpp"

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

NextStage next_stage(std::span<const House> houses, const assets::BuildingTable& buildings, const City& city) {
    NextStage s;
    const auto& classes = buildings.resident_classes();
    for (std::size_t k = city.inhabitants.size(); k-- > 0;) {
        if (city.inhabitants[k] != 0) {
            s.cls = static_cast<std::uint8_t>(k);
            break;
        }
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
    for (const House& h : houses) {
        if (h.island != city.island || h.city != city.index || h.resident_class != s.cls) {
            continue;
        }
        ++s.houses;
        if (h.inhabitants() >= classes[s.cls].max_per_house) {
            ++s.full;
            s.services = s.services || has_services(h, buildings, next);
        }
    }
    return s;
}

}  // namespace o1602::sim::ai
