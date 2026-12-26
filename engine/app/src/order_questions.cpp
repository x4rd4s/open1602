// SPDX-License-Identifier: GPL-3.0-or-later
#include "order_questions.hpp"

#include <algorithm>
#include <string_view>
#include <variant>
#include <vector>

#include "names.hpp"

#include "o1602/sim/construction.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

sim::PlayerId target_owner(const sim::World& world, const sim::Target& t) {
    switch (t.kind) {
        case sim::Target::Kind::Ship: {
            const sim::Ship* s = world.ship(t.ship);
            return s != nullptr ? s->owner : sim::kNoPlayer;
        }
        case sim::Target::Kind::Soldier: {
            const sim::Soldier* s = world.soldier(t.ship);
            return s != nullptr ? s->owner : sim::kNoPlayer;
        }
        case sim::Target::Kind::Building:
            if (t.island < world.islands().size() &&
                world.islands()[t.island].map.contains(static_cast<std::int32_t>(t.x),
                                                       static_cast<std::int32_t>(t.y))) {
                return world.islands()[t.island].map.top(t.x, t.y).owner;
            }
            return sim::kNoPlayer;
        case sim::Target::Kind::City: {
            const sim::City* c = world.city(t.island, t.city);
            return c != nullptr ? c->owner : sim::kNoPlayer;
        }
        default:
            return sim::kNoPlayer;
    }
}

bool ship_attacks_kontor(const sim::World& world, sim::PlayerId local, sim::PlayerId owner, bool attack) {
    if (owner == local || owner == sim::kNoPlayer) {
        return false;
    }
    return attack || !world.diplomacy().may_trade(local, owner);
}

const sim::City* kontor_city(const sim::World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                             sim::TilePos origin) {
    for (const sim::City& c : world.cities()) {
        if (c.island != island || !c.warehouse_x || !c.warehouse_y) {
            continue;
        }
        const auto first =
            sim::building_at(world, buildings, c.island,
                             {static_cast<std::int32_t>(*c.warehouse_x), static_cast<std::int32_t>(*c.warehouse_y)});
        const std::vector<sim::TilePos> ports = sim::city_kontors(world, buildings, c);
        if ((first && first->origin == origin) || std::find(ports.begin(), ports.end(), origin) != ports.end()) {
            return &c;
        }
    }
    return nullptr;
}

/// The question `key` before a war of `by` on `other`, with a warning when that war breaks one's word.
static std::string war_question(const sim::World& world, const char* key, sim::PlayerId by, const sim::Player& on,
                                sim::PlayerId other) {
    std::string question = ui::tr(key, {player_name(on)});
    return world.diplomacy().bound_by_word(by, other, world.time_ms()) ? ui::tr("dialog.war_breaks_word", {question})
                                                                       : question;
}

std::optional<std::string> order_question(const sim::World& world, const assets::BuildingTable& buildings,
                                          const assets::FigureTable& figures, sim::PlayerId local,
                                          const sim::Command& command) {
    if (const auto* d = std::get_if<sim::DemolishOrder>(&command)) {
        // A market, Kontor or tower whose land nothing else covers takes the buildings on it down
        // with it; the original does so without a word (S-035).
        const sim::DemolishLoss loss = sim::demolish_loss(world, buildings, *d);
        if (loss.any()) {
            return ui::tr("dialog.demolish_land", {std::to_string(loss.houses), std::to_string(loss.buildings)});
        }
        return std::nullopt;
    }
    if (const auto* c = std::get_if<sim::ShipCommand>(&command);
        c != nullptr && c->op == sim::ShipCommand::Op::Scuttle) {
        const sim::Ship* s = world.ship(c->ship);
        // Windows-1252, as the fonts of the game have it.
        return ui::tr(s != nullptr && s->cart() ? "dialog.dismiss_cart" : "dialog.scuttle_ship",
                      {s != nullptr ? ship_name(*s) : std::string()});
    }
    if (const auto* c = std::get_if<sim::SoldierCommand>(&command);
        c != nullptr && c->op == sim::SoldierCommand::Op::Disband) {
        const sim::Soldier* s = world.soldier(c->soldier);
        const std::uint32_t cost = s != nullptr ? figures.disband_cost(s->figure) : 0;
        return ui::tr("dialog.disband_unit", {std::to_string(cost)});
    }
    if (const auto* o = std::get_if<sim::DiplomacyOrder>(&command);
        o != nullptr && o->kind == sim::DiplomacyOrder::Kind::Peace && o->value == sim::Treaty::None) {
        // Breaking a peace treaty is a declaration of war (the original does not ask, U-033).
        const sim::Diplomacy& d = world.diplomacy();
        const sim::Player* p = world.player(o->partner);
        if (p != nullptr && o->player < d.size() && o->partner < d.size() &&
            d.relation(o->player, o->partner).peace == sim::Treaty::Signed &&
            !d.war_barred(o->player, o->partner, world.time_ms())) {
            return war_question(world, "dialog.break_peace", o->player, *p, o->partner);
        }
    }
    sim::Target target;
    bool attack = false;
    if (const auto* o = std::get_if<sim::ShipOrder>(&command)) {
        target = o->target;
        attack = o->attack;
    } else if (const auto* so = std::get_if<sim::SoldierOrder>(&command)) {
        target = so->target;
        attack = so->attack;
    }
    if (!attack) {
        return std::nullopt;
    }
    // An attack that means war: not on the free trader, not at war already. An open offer of peace
    // (made or received after a declaration of war) is still war: no question either (Open1602).
    const sim::PlayerId other = target_owner(world, target);
    const sim::Player* p = world.player(other);
    const sim::Diplomacy& d = world.diplomacy();
    if (p == nullptr || other == local || world.behaviour(*p) == sim::FactionBehaviour::Trader || local >= d.size() ||
        other >= d.size() || d.relation(local, other).peace != sim::Treaty::Signed ||
        d.war_barred(local, other, world.time_ms())) {
        return std::nullopt;
    }
    return war_question(world, "dialog.declare_war", local, *p, other);
}

}  // namespace o1602::app
