// SPDX-License-Identifier: GPL-3.0-or-later
//
// Open1602's strategy planner for the improved computers (not Rules::bugs.classic_ai): a character
// drawn once per game, and every half to whole minute a look at every rival, human or computer,
// which gives a stance towards each and the computer's goal for now. The goal and the character
// steer the army target, the gold a colony waits for and the peace offers among computers.
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include "ai_engine.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"

#include "o1602/sim/consumption.hpp"
#include "o1602/sim/mission.hpp"

namespace o1602::sim::ai {

namespace {

constexpr std::uint32_t kNearSeconds = 240;  // a rival whose city lies within four minutes at sea is near
constexpr std::int32_t kPartnerMood = 20;    // a friendlier mood makes a partner
constexpr std::int32_t kHostileMood = -60;   // an angrier one an enemy
constexpr std::uint32_t kMinStrategyMs = 10'000;
constexpr std::uint64_t kWarCheckMs = 600'000;  // a war plan is looked at every ten minutes
constexpr std::int64_t kLookMinutes = kWarCheckMs / 60'000;
constexpr std::uint8_t kWarFails = 3;            // ... and given up after three looks without progress
constexpr std::uint64_t kWarRestMs = 1'800'000;  // half an hour of peace before the next war
// Alliances: offered from this mood on (accepted from half of it), ended below kAllianceEndMood;
// two allies at most; an ally joins a war declared on its partner within half an hour. An offer
// stands until the mood falls as low as would end an alliance: withdrawn at half the offer's mood,
// a mood swinging with trade had it offered again and again, a message each time. Withdrawn, it
// is offered to that partner again after an hour at the earliest.
constexpr std::int32_t kAllianceMood = 40;
constexpr std::int32_t kAllianceEndMood = -10;
constexpr std::uint32_t kMaxAllies = 2;
constexpr std::uint64_t kHelpMs = 1'800'000;
constexpr std::uint64_t kOfferPauseMs = 3'600'000;
// An ally that joins the war within kHelpMs earns trust, another loses it.
constexpr std::int32_t kHelpedTrust = 20;
constexpr std::int32_t kIgnoredTrust = -15;
constexpr std::uint64_t kGoalHoldMs = 600'000;  // a goal holds ten minutes, unless debt or a threat end it
// Deeper in debt than kRestructureMoney, a city that saves kRestructureSaving a minute or more is
// given up, a quarter of an hour after the last.
constexpr std::int32_t kRestructureMoney = -5000;
constexpr std::int32_t kRestructureSaving = 50;
constexpr std::uint64_t kRestructurePauseMs = 900'000;
// The war economy of an improved computer: in peace its army may cost a third of what its cities
// earn with their trade (taxes less running costs, sales less purchases); at war, arming or under
// threat three quarters of it, and besides a share of its gold above a small reserve: what it
// pays for an hour and a half under threat, three hours in a war of its own, six while it arms.
// At war it lets its gold fall to this debt before it gives up.
constexpr std::int32_t kArmyPeaceShare = 33;
constexpr std::int32_t kArmyWarShare = 75;
constexpr std::int64_t kWarReserve = 1000;
constexpr std::int64_t kWarSupplyReserve = 5;      // improved computers: gold for a war, in kWarReserve
constexpr std::int64_t kPeaceRunwayMinutes = 720;  // in peace twelve hours of its gold
constexpr std::int64_t kThreatRunwayMinutes = 90;
constexpr std::int64_t kWarRunwayMinutes = 180;
constexpr std::int64_t kArmingRunwayMinutes = 360;
constexpr std::int64_t kWarDebt = -2000;
// Below this, with its gold falling, a computer is broke: outside its war economy, which at war
// holds only until the first look without progress, it ends its war here ("out of gold").
constexpr std::int32_t kBrokeCash = 2000;
// Merlin (2026-11-24, feedback 16 K5): what a war party is paid for, in minutes of its upkeep: the
// three looks of ten minutes a war gets without progress before it ends.
constexpr std::int64_t kPartyRunwayMinutes = 30;

const char* goal_name(std::uint8_t g) {
    switch (g) {
        case goal::kMilitary:
            return "military";
        case goal::kGold:
            return "gold";
        case goal::kLand:
            return "land";
        default:
            return "economy";
    }
}

}  // namespace

namespace {

/// Whether a computer of strength `own` presses a near rival of threat `theirs` at `mood`, up to `most`.
bool presses_at(const StanceInput& in, std::uint32_t theirs, std::int32_t most) {
    return in.near && in.mood <= most && theirs != 0 &&
           std::uint64_t{in.own} * 100U >= std::uint64_t{theirs} * in.press;
}

}  // namespace

StanceStep stance_step(const StanceInput& in) {
    const auto presses = [&](std::int32_t most) { return presses_at(in, in.theirs, most); };
    if (in.allied) {
        return {stance::kPartner, "allied"};  // an ally is neither pressed nor fought
    }
    if (in.team_enemy) {
        // The war of two teams never ends: pressed by whoever is no weaker, by any character and on
        // any level. The weaker ones build up first: pressing too, they armed themselves poor.
        return {in.near && in.own != 0 && in.own >= in.theirs ? stance::kPressure : stance::kHostile, "enemy team"};
    }
    if (in.mood < kHostileMood) {
        return {stance::kHostile, "hostile"};
    }
    if (in.mood > kPartnerMood || (in.trade_partner && in.mood >= 0)) {
        return {stance::kPartner, "partner"};
    }
    if (presses(0)) {
        // Only a rival it does not like: a friendly neighbour is left in peace.
        return {stance::kPressure, "pressure"};
    }
    if (in.latch && in.previous == stance::kPressure && presses(kPartnerMood)) {
        // Open1602: an improved computer keeps pressing a rival it does not like until it likes it
        // (a partner's mood) or the rival is no longer near and weaker, as a player keeps his intent.
        // Each sale at the other's Kontor lifts the mood a little above 0 for a while, so the
        // pressure, and with it the war plan, came and went with the rhythm of the trade.
        return {stance::kPressure, "pressure", true};
    }
    return {stance::kNeutral, in.near ? "not weaker" : "not near"};
}

std::uint32_t Engine::strength(PlayerId viewer, PlayerId owner) const {
    // The armies and the fleets' cannons, as stronger() compares them.
    return seen_army(viewer, owner) + seen_cannons(viewer, owner) * unit_weights()[3];
}

std::uint32_t Engine::threat_of(PlayerId viewer, PlayerId owner) const {
    // On the harder levels a human counts as stronger than its army: the humans are the most
    // dangerous rivals. Nothing on the two easier levels.
    std::uint32_t s = strength(viewer, owner);
    const Player* pl = m_world.player(owner);
    if (pl != nullptr && pl->role == PlayerRole::Human && difficulty(viewer) >= 2) {
        const std::uint64_t pct =
            100U + std::uint64_t{m_world.balance().ai_human_threat_percent} * (difficulty(viewer) - 1U);
        s = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(std::uint64_t{s} * pct / 100U, std::numeric_limits<std::uint32_t>::max()));
    }
    return s;
}

bool Engine::outmatched(const AiPlayer& p) {
    // A rival that could attack it (as plan_strategy weighs them: a settling human or computer,
    // near) and is not at peace with it shows a stronger army than its own, as both are seen.
    const Diplomacy& d = m_world.diplomacy();
    const std::uint32_t own = view(p).strength(p.player);
    for (std::size_t bi = 0; bi < m_world.players().size(); ++bi) {
        const auto b = static_cast<PlayerId>(bi);
        const Player& pl = m_world.players()[bi];
        if (b == p.player || pl.status != PlayerStatus::Playing ||
            (pl.role != PlayerRole::Human && pl.role != PlayerRole::Computer) ||
            m_world.behaviour(pl) != FactionBehaviour::Settlers) {
            continue;
        }
        const bool peace = d.allied(p.player, b) || d.relation(p.player, b).peace == Treaty::Signed;
        if (outmatched_by(rival_near(p, b, nullptr), peace, view(p).threat(b), own)) {
            return true;
        }
    }
    return false;
}

bool Engine::outmatched_by(bool near, bool peace, std::uint32_t theirs, std::uint32_t own) noexcept {
    return near && !peace && theirs > own;
}

std::uint8_t Engine::stance_of(const AiPlayer& p, PlayerId other) const {
    return other < p.strategy.stances.size() ? p.strategy.stances[other] : stance::kNeutral;
}

std::int32_t Engine::colony_money(const AiPlayer& p) const {
    return colony_money(p, p.settle.plan_crop);
}

std::int32_t Engine::colony_money(const AiPlayer& p, std::uint8_t crop) const {
    if (const std::optional<Commitment> small = gain_colony(p, crop)) {
        return static_cast<std::int32_t>(small->cost);
    }
    const std::uint8_t g = p.strategy.goal;
    // Open1602: the aggressor goes after land with that gold whatever its goal.
    if (rivals() && (g == goal::kLand || g == goal::kGold || aggressor(p))) {
        return static_cast<std::int32_t>(std::min<std::uint32_t>(m_world.balance().ai_land_colony_money, 3000));
    }
    return 3000;
}

std::uint32_t Engine::army_percent(const AiPlayer& p) const {
    // The share of the rivals' armies and of its inhabitants' army a computer keeps: more while it
    // arms or as a conqueror, less as a trader. In debt it builds up its economy first.
    if (!rivals()) {
        return 100;
    }
    const Balance& bal = m_world.balance();
    std::uint32_t pct = 100;
    if (p.strategy.character == character::kConqueror) {
        pct = bal.ai_conqueror_army_percent;
    } else if (p.strategy.character == character::kTrader) {
        pct = bal.ai_trader_army_percent;
    }
    if (p.strategy.goal == goal::kMilitary) {
        pct = std::max(pct, bal.ai_military_army_percent);
    }
    return pct;
}

bool Engine::rival_near(const AiPlayer& p, PlayerId b, bool* unseen) {
    // A rival is near with a city on the home island or within four minutes at sea of the home
    // city. Open1602 (B5): only by the cities the computer knows of, as a player sees them on the
    // map; `unseen` tells whether an unknown city would have counted.
    const City* home = p.home_valid ? m_world.city(p.home_island, p.home_city) : nullptr;
    if (home == nullptr) {
        return false;
    }
    const auto home_at = city_point(*home);
    for (const City& c : m_world.cities()) {
        if (c.owner == b && (c.island == home->island || sail_seconds(p, home_at, city_point(c)) <= kNearSeconds)) {
            if (city_known(p, c)) {
                return true;
            }
            if (unseen != nullptr) {
                *unseen = true;
            }
        }
    }
    return false;
}

void Engine::deal_character(AiPlayer& p) {
    // The characters are dealt out: one of those the fewest other computers have, so that four
    // computers are not all of a kind.
    std::array<std::uint32_t, character::kIndustrialist + 1> taken{};
    for (const AiPlayer& o : m_state.players) {
        if (&o != &p && !o.pirates) {
            ++taken[o.strategy.character];
        }
    }
    // Keep ties in ID order, even when the saved pool skips the aggressor.
    const Rules& rules = m_sim.rules();
    std::uint32_t fewest = taken[character::kTrader];
    std::vector<std::uint8_t> open;
    for (std::uint8_t c = character::kTrader; c <= character::kIndustrialist; ++c) {
        if ((c == character::kAggressor && !rules.aggressors) ||
            (c == character::kIndustrialist && !rules.industrialists)) {
            continue;
        }
        if (taken[c] < fewest) {
            fewest = taken[c];
            open.clear();
        }
        if (taken[c] == fewest) {
            open.push_back(c);
        }
    }
    // Drawn from a copy of the computers' generator, which stays where it was: the games run as
    // before until the strategy acts.
    Random draw = rng();
    for (PlayerId i = 0; i <= p.player; ++i) {
        draw.next();
    }
    p.strategy.character = open[draw.below(static_cast<std::uint32_t>(open.size()))];
    log(p, "character %u", p.strategy.character);
}

void Engine::plan_strategy(AiPlayer& p) {
    const Balance& bal = m_world.balance();
    Strategy& st = p.strategy;
    if (st.character == character::kNone) {
        deal_character(p);
    }
    // Faster on harder levels: a minute on the easiest, ten seconds less per level.
    const std::uint64_t level_ms = std::uint64_t{bal.ai_strategy_level_seconds} * 1000U * difficulty(p.player);
    const std::uint64_t every_ms = std::uint64_t{bal.ai_strategy_seconds} * 1000U;
    const std::uint64_t pause_ms =
        std::max<std::uint64_t>(kMinStrategyMs, every_ms > level_ms ? every_ms - level_ms : 0);
    const std::uint64_t last_look_ms = st.next_ms - std::min(st.next_ms, pause_ms);  // the look before this one
    st.next_ms = now_ms() + pause_ms;

    if (player(p).money < 0) {
        // In debt: how each city fares, for the log only.
        for (const City* own_c : view(p).own_cities()) {
            const City& c = *own_c;
            std::string line;
            for (std::size_t k = 0; k < c.inhabitants.size(); ++k) {
                if (c.inhabitants[k] != 0) {
                    line += " class " + std::to_string(k) + ": " + std::to_string(c.inhabitants[k]) + " at " +
                            std::to_string(k < c.satisfaction.size() ? c.satisfaction[k] : 0) + "% tax " +
                            std::to_string(k < c.tax_rate.size() ? c.tax_rate[k] : 0) + ";";
                }
            }
            log(p, "in debt, city %u/%u:%s stock food %u cloth %u alcohol %u tobacco %u spices %u", c.island, c.index,
                line.c_str(), c.stock(ware::kFood) / kTon, c.stock(ware::kCloth) / kTon, c.stock(ware::kAlcohol) / kTon,
                c.stock(ware::kTobaccoGoods) / kTon, c.stock(ware::kSpices) / kTon);
        }
    }
    const std::size_t players = m_world.players().size();
    st.stances.resize(players, stance::kNeutral);
    const Diplomacy& d = m_world.diplomacy();
    const std::uint32_t own = view(p).strength(p.player);
    // A conqueror presses earlier, a trader later; harder levels press earlier too.
    std::uint32_t press = bal.ai_pressure_percent;
    if (st.character == character::kConqueror) {
        press = std::max<std::uint32_t>(100, press - 25);
    } else if (st.character == character::kTrader) {
        press += 50;
    }
    press = std::max<std::uint32_t>(100, press - std::min<std::uint32_t>(press - 100, 10U * difficulty(p.player)));
    bool threat = false;
    bool pressing = false;
    for (std::size_t bi = 0; bi < players; ++bi) {
        const auto b = static_cast<PlayerId>(bi);
        const Player& pl = m_world.players()[bi];
        if (b == p.player || pl.status != PlayerStatus::Playing ||
            (pl.role != PlayerRole::Human && pl.role != PlayerRole::Computer) ||
            m_world.behaviour(pl) != FactionBehaviour::Settlers) {
            st.stances[bi] = stance::kNeutral;
            continue;
        }
        const Relation& rel = d.relation(p.player, b);
        const std::int32_t mood = regard(p, b);
        const std::uint32_t theirs = view(p).threat(b);
        bool unseen = false;
        const bool near = rival_near(p, b, &unseen);
        if (unseen && !near) {
            log(p, "player %u is near only by cities on islands it has not discovered", b);
        }
        StanceInput in;
        in.allied = d.allied(p.player, b);
        in.team_enemy = team_enemies(m_world, p.player, b);
        // Open1602: the industrialist too respects its trading partners (docs/industrialist.md).
        in.trade_partner = rel.trade == Treaty::Signed &&
                           (st.character == character::kTrader || st.character == character::kIndustrialist);
        in.mood = mood;
        // An enemy team is fought wherever the computer knows a city of it.
        in.near = near || (in.team_enemy && !view(p).seen_cities(b).empty());
        in.own = own;
        in.theirs = theirs;
        in.press = press;
        in.previous = st.stances[bi];
        in.latch = rivals();
        const StanceStep step = stance_step(in);
        const std::uint8_t s = step.stance;
        if (step.held) {
            log(p, "keeps pressing player %u (mood %d, strength %u against %u)", b, mood, own, theirs);
        } else if (in.latch && in.previous == stance::kPressure && s != stance::kPressure) {
            log(p, "stops pressing player %u: %s (mood %d, near %d, strength %u against %u)", b, step.why, mood,
                near ? 1 : 0, own, theirs);
        }
        if (s != st.stances[bi]) {
            log(p, "stance towards player %u: %u (mood %d, strength %u against %u)", b, s, mood, own, theirs);
        }
        if (logging() && !sees_all(p.player)) {
            // The measurement of the information contract: the stance and the threat the whole
            // census would give (b's own view of itself is the whole).
            const std::uint32_t all = aggressor(p) ? strength(b, b) : threat_of(b, b);  // log only
            const bool press_seen = s == stance::kPressure;
            const bool press_all = (s == stance::kNeutral || s == stance::kPressure) && presses_at(in, all, 0);
            const bool threat_seen = (s == stance::kHostile || rel.peace == Treaty::None) && near && theirs > own;
            const bool threat_all = (s == stance::kHostile || rel.peace == Treaty::None) && near && all > own;
            if (all != theirs && (press_seen != press_all || threat_seen != threat_all)) {
                log(p, "seen: player %u strength %u (census %u), pressure %d (census %d), threat %d (census %d)", b,
                    theirs, all, press_seen, press_all, threat_seen, threat_all);
            }
        }
        st.stances[bi] = s;
        // An angry rival, or one at war with it, that is stronger and near is a threat; a peace
        // can end, but arming against every stronger neighbour at peace would set off a race.
        // One that ended its alliance with it lately may be about to attack.
        threat =
            threat || ((s == stance::kHostile || rel.peace == Treaty::None || d.bound_by_word(b, p.player, now_ms())) &&
                       near && theirs > own);
        pressing = pressing || s == stance::kPressure;
    }

    if (logging() && !sees_all(p.player)) {
        const LogOnly caches(*this);
        // The measurement of the information contract: the cannons and the army target the whole
        // census would give.
        for (std::size_t bi = 0; bi < players; ++bi) {
            const auto b = static_cast<PlayerId>(bi);
            const std::uint32_t seen = view(p).seen_cannons(b);
            const std::uint32_t all = seen_cannons(b, b);  // log only: the census
            if (b != p.player && seen != all) {
                log(p, "seen: player %u cannons %u (census %u)", b, seen, all);
            }
        }
        if (const std::uint32_t seen = army_target(p), all = army_target(p, true); seen != all) {
            log(p, "seen: army target %u (census %u)", seen, all);
        }
        std::uint32_t mounted = 0;
        std::uint32_t most = 0;
        std::uint32_t merchant_mounted = 0;
        std::uint32_t merchant_most = 0;
        own_cannons(p.player, true, mounted, most);
        own_cannons(p.player, false, merchant_mounted, merchant_most);
        log(p, "seen: own warships carry %u of %u cannons, merchant ships %u of %u, %zu ships seen in a fight", mounted,
            most, merchant_mounted, merchant_most, m_state.sightings.size());
    }

    // The goal: the economy first in debt; arms against a stronger enemy nearby or, as a conqueror,
    // against a weaker one; gold once the aristocrats are near without a gold mine; land as a
    // settler, or with gold to spare and few cities; else the economy. Open1602: the industrialist
    // has no standing goal of land; its colonies come from its needs (docs/industrialist.md).
    std::uint8_t g = goal::kEconomy;
    const std::int32_t money = player(p).money;
    bool aristocrats_near = false;
    for (const CityPlan& r : p.plans) {
        aristocrats_near = aristocrats_near || r.stage >= stage::kMerchants2;
    }
    // In debt, or losing gold with little left. Open1602: a war that gets somewhere, or a threat,
    // is worth a deficit for a while and a small debt (war_economy).
    const bool broke = short_of_gold(p);
    war_plan(p, broke);
    alliances(p, last_look_ms, broke);
    if (broke) {
        restructure(p);
        g = goal::kEconomy;
    } else if (threat || st.war_target != kNoPlayer || st.war_arming) {
        g = goal::kMilitary;
    } else if (aristocrats_near && !p.present[kSlotGoldMine]) {
        g = goal::kGold;
    } else if (p.cities < city_room(p) &&
               (st.character == character::kSettler || aggressor(p) || (money >= 8000 && settled_cities(p) < 3)) &&
               p.max_stage >= stage::kMain2) {
        g = goal::kLand;
    }
    // A goal holds a while, so that the computer does not change its mind with every look; debt
    // and a threat change it at once.
    if (g != st.goal && !broke && g != goal::kMilitary && st.goal_ms != 0 && now_ms() - st.goal_ms < kGoalHoldMs) {
        return;
    }
    if (g != st.goal) {
        log(p, "goal: %s", goal_name(g));
        st.goal_ms = now_ms();
    }
    st.goal = g;
}

void Engine::restructure(AiPlayer& p) {
    // Open1602: an improved computer deep in debt and still losing gold gives up a city whose
    // running costs are well above its taxes: its buildings cost whether anybody lives there or not,
    // and a colony that cannot pay for itself drags the whole economy down for good. Never the home
    // city or its largest one, nor a city that makes what another of its cities lacks; only one
    // whose loss covers a good part of the deficit, or where nobody lives, and one at a time with a
    // pause between, so that the last one shows in the income first.
    if (!rivals() || p.pirates || player(p).money >= kRestructureMoney) {
        return;
    }
    const std::int32_t deficit = -net_income(p);
    if (deficit <= 0) {
        return;
    }
    const std::uint64_t now = now_ms();
    for (const auto& [island, at] : p.left_islands) {
        if (at <= now && now - at < kRestructurePauseMs) {
            return;
        }
    }
    for (const CityPlan& r : p.plans) {
        if ((r.flags & city_flag::kAbandon) != 0) {
            return;  // one is being given up already
        }
    }
    const City* home = home_city(p);
    const City* largest = nullptr;
    std::vector<const City*> own;
    for (const City* own_c : view(p).own_cities()) {
        const City& c = *own_c;
        own.push_back(&c);
        if (largest == nullptr || population(c) > population(*largest)) {
            largest = &c;
        }
    }
    // Whether city c makes a ware that another inhabited city of the computer wants and lacks.
    const auto& classes = m_buildings.resident_classes();
    const std::uint8_t food = m_buildings.food_ware();
    const auto supplies = [&](const City& c) {
        for (const City* o : own) {
            if (o == &c || population(*o) == 0) {
                continue;
            }
            std::vector<std::uint8_t> wares{food};
            for (std::size_t k = 0; k < classes.size() && k < o->inhabitants.size(); ++k) {
                if (o->inhabitants[k] != 0) {
                    for (const assets::ResidentClass::Need& n : classes[k].needs) {
                        wares.push_back(n.ware);
                    }
                }
            }
            for (const std::uint8_t w : wares) {
                if (supply(*o, w) < demand(*o, w) && supply(c, w) > 0) {
                    return true;
                }
            }
        }
        return false;
    };
    const std::vector<std::int32_t>& costs = flows().costs;
    const std::int32_t enough = std::max(kRestructureSaving, deficit / 4);
    CityPlan* worst = nullptr;
    std::int32_t worst_net = 0;
    for (CityPlan& r : p.plans) {
        const City* c = m_world.city(r.island, r.city);
        if (c == nullptr || c == home || c == largest || c->owner != p.player) {
            continue;
        }
        const auto i = static_cast<std::size_t>(c - m_world.cities().data());
        const std::int32_t net = tax_income(*c, m_buildings) - costs[i];
        if (-net >= (population(*c) == 0 ? kRestructureSaving : enough) && net < worst_net && !supplies(*c)) {
            worst = &r;
            worst_net = net;
        }
    }
    if (worst == nullptr) {
        return;
    }
    worst->flags |= city_flag::kAbandon;
    p.left_islands.emplace_back(worst->island, std::max<std::uint64_t>(now, 1));
    log(p, "in debt (gold %d, income %d): gives up city %u/%u, which costs %d a minute", player(p).money, -deficit,
        worst->island, worst->city, -worst_net);
}

bool Engine::short_of_gold(const AiPlayer& p) const {
    const std::int32_t money = player(p).money;
    return war_economy(p) ? money < kWarDebt : money < 0 || (net_income(p) < 0 && money < kBrokeCash);
}

bool settle_grace(bool aggressor, std::uint8_t fails, bool carried, bool broke, std::int64_t cash, std::int64_t net,
                  std::int64_t minutes) noexcept {
    return aggressor && fails < kAggressorSettleFails && carried && !broke && cash + net * minutes >= 0;
}

bool Engine::war_economy(const AiPlayer& p) const {
    // A war of its own that has not failed a look yet, or a stronger enemy nearby (the goal
    // military without a war plan or arming for one).
    if (!rivals() || p.pirates || military_cost(p) == 0) {
        return false;
    }
    const Strategy& st = p.strategy;
    if (st.war_target != kNoPlayer) {
        return st.war_fails == 0;
    }
    // Between fixed teams the stronger enemy nearby never goes away: arming against it on debt ran
    // the weaker computers down for good.
    return st.goal == goal::kMilitary && !st.war_arming && player(p).team == 0;
}

std::int32_t Engine::army_budget(const AiPlayer& p) const {
    const Strategy& st = p.strategy;
    if (st.war_arming && st.war_target == kNoPlayer) {
        return arming_budget(p);
    }
    const std::int64_t earned = std::max<std::int64_t>(0, std::int64_t{civil_income(p)} + trade_balance(player(p)));
    if (st.war_target == kNoPlayer && st.goal != goal::kMilitary) {
        const std::int64_t saved = std::max<std::int64_t>(0, army_cash(p) - kWarReserve) / kPeaceRunwayMinutes;
        return static_cast<std::int32_t>(
            std::min<std::int64_t>(earned * kArmyPeaceShare / 100 + saved, std::numeric_limits<std::int32_t>::max()));
    }
    const std::int64_t civil = earned * kArmyWarShare / 100;
    const std::int64_t minutes = st.war_target != kNoPlayer ? kWarRunwayMinutes : kThreatRunwayMinutes;
    const std::int64_t runway = std::max<std::int64_t>(0, army_cash(p) - kWarReserve) / minutes;
    return static_cast<std::int32_t>(std::min<std::int64_t>(civil + runway, std::numeric_limits<std::int32_t>::max()));
}

bool Engine::party_paid(std::int64_t money, std::uint32_t lacking, std::int32_t unit_upkeep,
                        std::int32_t net) noexcept {
    // The soldiers a war party lacks, and the deficit its cities run already, for the time its war
    // has left without progress, from the gold above the broke line.
    const std::int64_t spare = money - kBrokeCash;
    const std::int64_t per_minute = std::int64_t{lacking} * unit_upkeep - std::min<std::int32_t>(0, net);
    return lacking != 0 && spare > 0 && per_minute * kPartyRunwayMinutes <= spare;
}

bool Engine::party_paid(const AiPlayer& p) const {
    return party_paid(player(p).money, war_party_lacking(p), unit_upkeep_estimate(p), net_income(p));
}

std::int32_t Engine::arming_budget(const AiPlayer& p) const {
    // Arming for a war of its own: its civil income and a small share of its gold, as the war is
    // not won yet.
    const std::int64_t earned = std::max<std::int64_t>(0, std::int64_t{civil_income(p)} + trade_balance(player(p)));
    const std::int64_t civil = earned * kArmyWarShare / 100;
    const std::int64_t runway = std::max<std::int64_t>(0, army_cash(p) - kWarReserve) / kArmingRunwayMinutes;
    return static_cast<std::int32_t>(std::min<std::int64_t>(civil + runway, std::numeric_limits<std::int32_t>::max()));
}

std::int64_t Engine::army_cash(const AiPlayer& p) const {
    // Open1602: the aggressor's army is not paid from the gold kept for a colony under way (reserved):
    // in the r3 benches its recruiting while a colony was founded ran it into debt.
    return std::int64_t{player(p).money} - (aggressor(p) ? reserved(p) : 0);
}

std::uint32_t Engine::war_measure(const AiPlayer& p, PlayerId target) const {
    // What a war takes from its target: its inhabitants, and a city counts as fifty more.
    // Open1602 (B1): only the cities the computer knows of, whose inhabitants a player reads on the
    // map; with sees_all() every city.
    std::uint32_t n = 0;
    for (const City& c : m_world.cities()) {
        if (c.owner == target && city_known(p, c)) {
            n += population(c) + 50U;
        }
    }
    return n;
}

void Engine::end_war(AiPlayer& p, const char* why) {
    Strategy& st = p.strategy;
    const PlayerId b = st.war_target;
    log(p, "ends the war on player %u: %s", b, why);
    remember_attackers(p);  // one that declared since the last look at the treaties too
    std::erase(st.grievances, b);
    st.war_target = kNoPlayer;
    st.raid = false;
    st.raid_until_ms = 0;
    st.war_ended_ms = now_ms();
    st.war_party = 0;
    st.war_party_city = 0;
    // Ships on their way against it are called back.
    for (ShipNote& n : p.ships) {
        const bool surprise = n.mission == kMissionStage || n.mission == kMissionSurprise;
        if ((n.mission < 5 || n.mission > 9) && n.mission != kMissionBreach && !surprise) {
            continue;
        }
        const bool at_city = n.mission <= 6 || n.mission == kMissionBreach;
        const City* c = at_city ? param_city(n.param) : nullptr;
        const PlayerId against = surprise       ? static_cast<PlayerId>(n.param >> 24)
                                 : !at_city     ? static_cast<PlayerId>(n.param & 0xFF)
                                 : c != nullptr ? c->owner
                                                : kNoPlayer;
        if (against == b) {
            if (Ship* s = m_world.ship(n.id)) {
                mission_end(p, *s, n);
            }
        }
    }
    if (m_world.player(b) != nullptr && m_world.diplomacy().relation(p.player, b).peace == Treaty::None &&
        !teams_bind(m_world, p.player, b)) {
        DiplomacyOrder o;
        o.player = p.player;
        o.partner = b;
        o.kind = DiplomacyOrder::Kind::Peace;
        o.value = Treaty::Offered;
        execute(o);
    }
}

void Engine::war_plan(AiPlayer& p, bool broke) {
    // A war is planned against a rival it presses: near, not liked, clearly weaker. A conqueror
    // wages one on any level, a settler from the third level on, a trader only on the hardest;
    // humans are spared on the easiest. Every ten minutes it looks whether the war gets anywhere
    // (the target lost a twentieth of its inhabitants and cities); after three looks without
    // progress, or in debt, it offers peace and keeps the peace for half an hour.
    Strategy& st = p.strategy;
    const std::uint8_t level = difficulty(p.player);
    if (logging() && aggressor(p)) {
        const City* port = staging_city(p);
        log(p, "surprise check %s port %zu island %u",
            st.war_target != kNoPlayer                        ? "war"
            : broke                                           ? "broke"
            : p.max_stage < stage::kMain                      ? "early"
            : player(p).scenario.has(scenario_flag::kPassive) ? "passive"
                                                              : "scan",
            port ? boarders(p, *port).size() : 0U, port ? soldiers_on_island(p.player, port->island) : 0U);
    }
    // Open1602: an appeasement holds while the peace the aggressor offered that player stands;
    // signed, or refused with a declaration of war, it is over.
    std::erase_if(st.appeased,
                  [&](PlayerId b) { return m_world.diplomacy().relation(p.player, b).peace != Treaty::Offered; });
    if (st.war_target != kNoPlayer) {
        const Player* t = m_world.player(st.war_target);
        if (t == nullptr || t->status != PlayerStatus::Playing || own_city_count(st.war_target) == 0) {
            end_war(p, "the target is gone");
            return;
        }
        if (m_world.diplomacy().relation(p.player, st.war_target).peace == Treaty::Signed) {
            end_war(p, "peace was made");
            return;
        }
        // Open1602: the aggressor can be appeased (tribute): it offers peace once it likes its
        // target well enough, and signs the target's offer then (diplomacy). Its own offer stands
        // with no attack on the target until it is signed (target_scan); a computer signs it.
        if (aggressor(p) && !team_enemies(m_world, p.player, st.war_target)) {
            const PlayerId b = st.war_target;
            const std::int32_t mood = m_world.diplomacy().mood(m_world, p.player, b, 0, now_ms(), false);
            if (mood >= kAggressorPeaceMood) {
                log(p, "appeased by player %u (mood %d)", b, mood);
                end_war(p, "appeased");  // offers peace, unless the target has offered it
                if (m_world.diplomacy().relation(p.player, b).peace == Treaty::Received) {
                    DiplomacyOrder o;
                    o.player = p.player;
                    o.partner = b;
                    o.kind = DiplomacyOrder::Kind::Peace;
                    o.value = Treaty::Signed;
                    execute(o);
                }
                if (m_world.diplomacy().relation(p.player, b).peace == Treaty::Offered && !appeased_by(p, b)) {
                    st.appeased.push_back(b);
                }
                return;
            }
        }
        if (broke) {
            end_war(p, "out of gold");
            return;
        }
        if (st.raid && (now_ms() >= st.war_check_ms || raid_stop(p) != nullptr)) {
            end_war(p, now_ms() >= st.war_check_ms ? "raid over" : "raid over: passive or short of gold");
            return;
        }
        // Open1602 (docs/industrialist.md): the industrialist fights only for a
        // reason (war_motive). It looks again whether one is left at each war look, and at once when
        // the target offers peace: an attacker that asks for peace is let off. An ally's
        // war with the target is no reason.
        if (industrialist(p) && !team_enemies(m_world, p.player, st.war_target) &&
            (now_ms() >= st.war_check_ms ||
             m_world.diplomacy().relation(p.player, st.war_target).peace == Treaty::Received)) {
            if (war_motive(p, st.war_target) == nullptr) {
                end_war(p, "its objective is gone");
                return;
            }
        }
        if (now_ms() >= st.war_check_ms) {
            const std::uint32_t m = war_measure(p, st.war_target);
            if (std::uint64_t{m} * 100U <= std::uint64_t{st.war_measure} * 95U) {
                st.war_fails = 0;
            } else if (!team_enemies(m_world, p.player, st.war_target) || !party_paid(p)) {
                // Against an enemy team it goes on while it gathers the party the next city takes.
                ++st.war_fails;
            }
            log(p, "war on player %u: measure %u (was %u), %u looks without progress", st.war_target, m, st.war_measure,
                st.war_fails);
            if (logging() && !sees_all(p.player)) {
                // The measurement of the information contract: what the whole census holds.
                log(p, "war on player %u: census %u inhabitants in %u cities", st.war_target,
                    total_population(st.war_target), own_city_count(st.war_target));
            }
            st.war_measure = m;
            st.war_check_ms = now_ms() + kWarCheckMs;
            if (st.war_fails >= kWarFails) {
                end_war(p, "no progress");
                return;
            }
            // Open1602: the aggressor's home food, made up from its stock, has to last to the next
            // look; without a home there is none.
            if (const City* home = home_city(p);
                aggressor(p) && (home == nullptr || (!team_enemies(m_world, p.player, st.war_target) &&
                                                     !home_food_lasts(p, *home, kLookMinutes)))) {
                end_war(p, "its home's food runs short");
                return;
            }
            // Open1602: the aggressor in debt by the test of this look (short_of_gold after
            // war_fails; a look with progress keeps the war's allowance) ends its war, whatever
            // colony its savings may yet carry (war_colony_affordable).
            if (aggressor(p) && short_of_gold(p)) {
                end_war(p, "out of gold");
                return;
            }
            // Open1602 (gate f36): the test the war was started with holds at each look. Once the
            // computer could no longer settle what it razes, it stops: of the wars that razed and
            // gained nothing, the attackers' budgets refused a colony within ten minutes of the
            // razing in 21 of 28 razings. The aggressor goes on while its army is carried and its
            // cash lasts to the next look, until kAggressorSettleFails looks in a row without
            // progress: its own mobilising made the colony's budget fail. Solvent now, by the test
            // of a look without progress (short_of_gold after war_fails).
            // Retaliation, and land on an island of its own, need no colony (war_motive).
            const bool settled = industrialist(p) && !holds_wanted_crop(p, st.war_target);
            if (rivals() && !settled && !team_enemies(m_world, p.player, st.war_target) &&
                !war_settles(settle_room(p), war_colony_affordable(p))) {
                const Budget b = gold_budget(p);
                if (settle_grace(aggressor(p), st.war_fails, war_carried(p), short_of_gold(p), b.cash, b.net,
                                 kLookMinutes)) {
                    log(p, "war on player %u goes on, though it could not settle what it razes now", st.war_target);
                } else {
                    end_war(p, "could not settle what it razes");
                }
            }
        }
        return;
    }
    // First it arms (the goal military), from its main city on; the war comes once the army and
    // the gold are there.
    st.war_arming = false;
    // Why the war on a rival it presses waits, each time the reason changes (only the log).
    const auto held = [&](const char* why) {
        if (!logging() || std::ranges::find(st.stances, stance::kPressure) == st.stances.end()) {
            return;
        }
        if (m_war_held_logged.size() <= p.player) {
            m_war_held_logged.resize(std::size_t{p.player} + 1);
        }
        if (m_war_held_logged[p.player] != why) {
            m_war_held_logged[p.player] = why;
            log(p, "no war yet: %s", why);
        }
    };
    if (broke || p.max_stage < stage::kMain || player(p).scenario.has(scenario_flag::kPassive)) {
        held(broke ? "short of gold" : "early or passive");
        return;
    }
    // Open1602: with teams at war for good every character fights, an aggressor with the army and the
    // gold for it too: on raids of one ship it sat on 200000 gold beside the last enemy city.
    const Balance& bal = m_world.balance();
    const bool teams = presses_team_enemy(p);
    const auto counts = army_counts(p.player);  // of soldiers, not the cannons of its ships: the war is won on land
    const std::uint32_t units = counts[0] + counts[1] + counts[2] + counts[3];
    const bool ready = units >= bal.ai_war_units && player(p).money >= static_cast<std::int64_t>(bal.ai_war_money);
    if (aggressor(p) && !(teams && ready)) {
        stage_attack(p);
        return;
    }
    const bool willing = st.character == character::kConqueror ||
                         (character::decides_as(st.character) == character::kSettler && level >= 2) || level >= 3 ||
                         teams;
    // Open1602 (docs/industrialist.md): the industrialist starts no war without
    // a reason (war_motive), on any level; it answers a declared war on every level.
    const bool motive_only = industrialist(p);
    bool struck = false;
    for (std::size_t bi = 0; motive_only && bi < st.stances.size(); ++bi) {
        struck = struck || retaliates(p, static_cast<PlayerId>(bi));
    }
    const char* gap = !willing && !struck ? "not willing" : war_supply_gap(p);
    if (gap == nullptr && st.war_ended_ms != 0 && now_ms() - st.war_ended_ms < kWarRestMs) {
        gap = "rest";
    }
    if (gap != nullptr) {
        held(gap);
        return;
    }
    // Open1602: an improved computer starts a war only when it could found a colony on the island
    // a razed city frees: below its city limit and with a colony its budget accepts now. In gate
    // f30, 13 of the 16 cities razed in wars gained the attacker nothing: a third player took the
    // island or it stayed empty, while the attacker's budget refused the colony or it stood at the
    // limit.
    // Merlin (2026-11-24): an island its war frees it may settle above its city limit, so with the
    // scaled limit the limit no longer stops the war.
    // An enemy team is fought to be razed, whoever settles there afterwards.
    // The industrialist's retaliation and its war for land beside its capital found none
    // (holds_wanted_crop asks for the colony itself).
    if (rivals() && !motive_only && !teams && !war_settles(settle_room(p), war_colony_affordable(p))) {
        held("could not settle what it razes");
        return;
    }
    const std::uint32_t own = view(p).strength(p.player);
    PlayerId best = kNoPlayer;
    std::uint64_t best_ratio = 0;
    std::uint8_t best_motive = 0;
    const char* best_why = nullptr;
    for (std::size_t bi = 0; bi < st.stances.size(); ++bi) {
        const auto b = static_cast<PlayerId>(bi);
        const Player* pl = m_world.player(b);
        if (pl == nullptr || (pl->role == PlayerRole::Human && level == 0) || spares(p, b)) {
            continue;
        }
        const bool answers = motive_only && retaliates(p, b);
        if (st.stances[bi] != stance::kPressure && !answers &&
            !(motive_only && st.stances[bi] == stance::kHostile && rival_near(p, b, nullptr))) {
            continue;
        }
        if (m_world.diplomacy().war_barred(p.player, b, now_ms())) {
            continue;
        }
        if (motive_only && !answers && !willing) {
            continue;
        }
        const std::uint64_t ratio = std::uint64_t{own} * 1000U / std::max<std::uint32_t>(1, view(p).threat(b));
        // Open1602 (Merlin, 2026-11-23): an improved computer that has to plant a good on
        // half-fertile land, with no free island to grow it fully, turns its war on a rival that
        // holds such an island (holds_wanted_crop) before any other it presses.
        // The industrialist answers an attacker first, and starts nothing against a stronger rival.
        const char* why = motive_only                           ? war_motive(p, b)
                          : rivals() && holds_wanted_crop(p, b) ? "an island that grows a crop it lacks"
                                                                : nullptr;
        if (motive_only && !team_enemies(m_world, p.player, b) && (why == nullptr || ratio < 1000)) {
            continue;
        }
        const std::uint8_t motive = answers ? 2 : why != nullptr ? 1 : 0;
        if (motive > best_motive || (motive == best_motive && ratio > best_ratio)) {
            best = b;
            best_ratio = ratio;
            best_motive = motive;
            best_why = why;
        }
    }
    if (best == kNoPlayer) {
        held("no target");
        return;
    }
    if (!ready) {
        // Open1602: only if its economy carries the army it needs, with the gold it may spend on it.
        if (pays_upkeep(m_world, player(p))) {
            const std::int64_t per_unit = unit_upkeep_estimate(p);
            if (per_unit * std::max<std::uint32_t>(units, bal.ai_war_units) > arming_budget(p)) {
                held("army not affordable");
                return;
            }
        }
        held("arming");
        st.war_arming = true;
        return;
    }
    if (!war_carried(p)) {
        held("upkeep not carried");
        return;
    }
    // Open1602 (issue 1210): and only with a city of it that the soldiers and ships there are now
    // could take. Half of the wars ended without a single attack, their armies raised and disbanded
    // for nothing. Short of ships alone it orders those first (war_ships_wanted).
    // Against an enemy team it goes to war too for a city whose towers take a party it can pay
    // (note_war_party), and arms for that in the war: it waited for hours, its gold unspent.
    // Weighed as in the war already; without a landing ship no attack comes of it.
    if (rivals()) {
        st.war_target = best;
        const bool reached = war_target_in_reach(p, best);
        const bool paid = team_enemies(m_world, p.player, best) && !landing_ships(p).empty() && party_paid(p);
        st.war_target = kNoPlayer;
        if (!reached && !paid) {
            st.war_party = 0;
            st.war_party_city = 0;
            held(landing_ships(p).empty() ? "no landing ship" : "no city in reach");
            st.war_arming = true;
            st.war_arming = war_ships_wanted(p) > 0;
            return;
        }
    }
    log(p, "%s player %u (war plan, %u soldiers, strength %u against %u%s%s)",
        best_motive == 2 ? "takes up the war of" : "declares war on", best, units, own, view(p).threat(best),
        best_why != nullptr ? ", for " : "", best_why != nullptr ? best_why : "");
    start_war(p, best);
}

bool Engine::war_declared_on(PlayerId a, PlayerId x, std::uint64_t since) const {
    const Diplomacy& d = m_world.diplomacy();
    if (d.relation(a, x).peace != Treaty::None) {
        return false;
    }
    const std::uint64_t now = now_ms();
    return std::ranges::any_of(d.events(a), [&](const DiplomacyEvent& e) {
        return e.type == DiplomacyEventType::WarDeclared && e.partner == x && e.time_ms >= since && e.time_ms <= now;
    });
}

bool Engine::retaliates(const AiPlayer& p, PlayerId b) const {
    // The event of the declaration is the memory of the attack: it outlives its share of the mood. A
    // war of its own is remembered by the other side alone, and once its answer is over (war_ended_ms)
    // only a new declaration calls for another. The pirates' wars are not answered with landings.
    // An attack while it fought another is remembered apart (grievances) and settled later, by breaking
    // a peace signed meanwhile too. An attacker that asks for peace now is let off.
    if (!industrialist(p) || !is_settler(b) || view(p).seen_city_count(b) <= 1) {
        return false;
    }
    const Diplomacy& d = m_world.diplomacy();  // ai-view: eigen: its own treaties
    return war_declared_on(p.player, b, p.strategy.war_ended_ms) ||
           (d.relation(p.player, b).peace != Treaty::Received &&
            std::ranges::find(p.strategy.grievances, b) != p.strategy.grievances.end());
}

void Engine::remember_attackers(AiPlayer& p) {
    Strategy& st = p.strategy;
    if (!industrialist(p) || st.war_target == kNoPlayer) {
        return;
    }
    const Diplomacy& d = m_world.diplomacy();  // ai-view: eigen: what it remembers itself
    for (const DiplomacyEvent& e : d.events(p.player)) {
        if (e.type != DiplomacyEventType::WarDeclared || e.partner == st.war_target || !is_settler(e.partner) ||
            std::ranges::find(st.grievances, e.partner) != st.grievances.end()) {
            continue;
        }
        if (e.time_ms >= st.war_since_ms || war_declared_on(p.player, e.partner, st.war_ended_ms)) {
            st.grievances.push_back(e.partner);
            log(p, "remembers the attack of player %u for after its war on player %u", e.partner, st.war_target);
        }
    }
}

const char* Engine::war_motive(const AiPlayer& p, PlayerId b) const {
    if (retaliates(p, b)) {
        return "the war it declared";
    }
    if (holds_wanted_crop(p, b)) {
        return "an island that grows a crop it lacks";
    }
    const City* capital = growth_capital(p);
    if (capital != nullptr && !m_world.diplomacy().allied(p.player, b) &&
        !room_beside(free_land(capital->island, MapCell::kNoCity, nullptr)) &&
        std::ranges::any_of(view(p).seen_cities(b), [&](const City* c) { return c->island == capital->island; })) {
        return "land on its capital's full island";
    }
    return nullptr;
}

bool Engine::welcomes(const AiPlayer& p, PlayerId b, std::uint16_t island) const {
    const Diplomacy& d = m_world.diplomacy();
    const Relation& rel = d.relation(p.player, b);
    if (!industrialist(p) || !(d.allied(p.player, b) || (rel.peace == Treaty::Signed && rel.trade == Treaty::Signed))) {
        return false;
    }
    const std::uint64_t now = now_ms();
    const bool attacked = std::ranges::any_of(d.events(p.player), [&](const DiplomacyEvent& e) {
        return e.type == DiplomacyEventType::WarDeclared && e.partner == b &&
               diplomacy_event_value(e.type, now >= e.time_ms ? now - e.time_ms : 0) != 0;
    });
    return !attacked && room_beside(free_land(island, MapCell::kNoCity, nullptr));
}

bool Engine::ended_trade(const AiPlayer& p, PlayerId b) const {
    const auto& events = m_world.diplomacy().events(p.player);
    const std::uint64_t now = now_ms();
    return std::ranges::any_of(events, [&](const DiplomacyEvent& e) {
        return e.type == DiplomacyEventType::TradeCancelled && e.partner == b &&
               diplomacy_event_value(e.type, now >= e.time_ms ? now - e.time_ms : 0) != 0 &&
               std::ranges::none_of(events, [&](const DiplomacyEvent& w) {
                   return w.type == DiplomacyEventType::WarDeclared && w.partner == b && w.time_ms >= e.time_ms;
               });
    });
}

std::int32_t Engine::regard(const AiPlayer& p, PlayerId b, bool tribute) const {
    bool shared = false;
    bool welcome = true;
    if (industrialist(p)) {
        const std::vector<const City*> theirs = view(p).seen_cities(b);
        for (const City* own : view(p).own_cities()) {
            if (std::ranges::any_of(theirs, [&](const City* c) { return c->island == own->island; })) {
                shared = true;
                welcome = welcome && welcomes(p, b, own->island);
            }
        }
    }
    const bool territory = !(shared && welcome);
    return m_world.diplomacy().mood(m_world, p.player, b, 0, now_ms(), true, tribute, territory);
}

bool Engine::good_grown(const AiPlayer& p, std::uint8_t good) const {
    return std::ranges::any_of(m_crops, [&](const Crop& k) { return k.good == good && crop_available(p, k.field); });
}

bool Engine::needs_island(const AiPlayer& p, std::uint16_t island) const {
    // Not asking for an empty store as holds_wanted_crop does: a load may arrive while the war is fought.
    if (const std::uint8_t crop = goal_crop(p);
        crop != 0 && knows_crops(p, island) && view(p).free_deposit(island, crop)) {
        return true;
    }
    return knows_crops(p, island) && std::ranges::any_of(m_crops, [&](const Crop& k) {
               return view(p).grows(island, k.field) && goods_short(p.player, k.good) != 0 && !good_grown(p, k.good);
           });
}

bool Engine::presses_team_enemy(const AiPlayer& p) const {
    for (std::size_t bi = 0; bi < p.strategy.stances.size(); ++bi) {
        if (p.strategy.stances[bi] == stance::kPressure && team_enemies(m_world, p.player, static_cast<PlayerId>(bi))) {
            return true;
        }
    }
    return false;
}

bool Engine::war_target_in_reach(AiPlayer& p, PlayerId b) {
    // The Industrialist's war for the land beside its capital (war_motive) needs no ship: the soldiers
    // on that island walk to the city.
    if (industrialist(p) && std::ranges::any_of(m_world.cities(), [&](const City& c) {  // ai-view: gesehen: city_known
            return c.owner == b && city_known(p, c) && soldiers_on_island(p.player, c.island) != 0;
        })) {
        return true;
    }
    return !landing_ships(p).empty() &&
           std::ranges::any_of(m_world.cities(), [&](const City& c) {  // ai-view: gesehen: city_known
               std::size_t convoy = 0;
               return c.owner == b && city_known(p, c) && attack_ok(p, c, convoy);
           });
}

bool Engine::holds_wanted_crop(const AiPlayer& p, PlayerId b) const {
    // A city of `b` stands on an island that grows fully a crop whose good p's cities lack now
    // (goods_short), while no free island grows it (fertile_island_free): what a player conquers
    // when there is no room for the colony. Only when it could found the colony on the island its
    // war frees: not at its city limit (probe p16, x3 o4-505-p3: P2 at 4 of 4 cities razed P1's
    // two fertile cities, and every colony check stopped at the limit), and not while its budget
    // refuses the colony (gate f29b, x3 g4-404-p0: P0 razed P2's city, its budget refused the
    // colony, and a third player took the island).
    const bool room = settle_room(p);
    // Open1602 (gate f43 read): lacking as a player sees it. Of 14 crop wars, 6 were declared for
    // crops the attacker's own islands grew already and 3 with 68 t or more of the good in store
    // (x3 o4-808-p0: P3 fell to such a war): used beyond what is made (goods_short) is not enough.
    const auto dry = [&](std::uint8_t good) {
        return std::ranges::any_of(m_world.cities(), [&](const City& c) {
            return c.owner == p.player && demand(c, good) != 0 && c.stock(good) == 0;
        });
    };
    for (const Crop& k : m_crops) {
        const std::uint8_t field = k.field;
        const std::uint8_t good = k.good;
        if (!crop_war_motive(crop_lacking(goods_short(p.player, good) != 0, good_grown(p, good), dry(good)),
                             room && colony_affordable(p, field), fertile_island_free(p, field))) {
            continue;
        }
        for (const City& c : m_world.cities()) {
            if (c.owner == b && view(p).grows(c.island, field) && knows_crops(p, c.island)) {
                return true;
            }
        }
    }
    return false;
}

bool Engine::settle_room(const AiPlayer& p) const {
    // Below the city limit, or (Merlin, 2026-11-24) with the scaled limit, where the island a war
    // frees may be settled above it.
    return view(p).own_city_count() < city_room(p) || m_sim.rules().computer_cities == ComputerCities::Scaled;
}

bool Engine::stock_covers(std::uint32_t shortfall, std::uint64_t held, std::uint64_t minutes) noexcept {
    return held >= std::uint64_t{shortfall} * minutes;
}

bool Engine::war_colony_affordable(const AiPlayer& p) const {
    const Budget b = spend_budget(p, Spend::Colony, planned_colony_gold(p));
    const Commitment c = colony_commitment(p, kAnyCrop);
    if (b.allows(c)) {
        return true;
    }
    // Only the war decision may wait for a room colony's savings until the first war look.
    // Founding still needs cash now; delivery and horizon retain their original forecasts.
    return aggressor(p) && room_saving(p) &&
           b.at(c, 0) + std::int64_t{earned_income(p)} * kLookMinutes >= b.cushion() &&
           b.at(c, std::min(c.delay, b.horizon)) >= b.cushion() && b.at(c, b.horizon) >= b.cushion();
}

bool Engine::war_settles(bool room, bool affordable) noexcept {
    return room && affordable;
}

bool Engine::crop_lacking(bool short_of, bool grown, bool dry) noexcept {
    return short_of && !grown && dry;
}

bool Engine::crop_war_motive(bool lacking, bool settles, bool free) noexcept {
    return lacking && settles && !free;
}

bool Engine::war_supplied(AiPlayer& p) {
    return war_supply_gap(p) == nullptr;
}

bool Engine::home_food_lasts(const AiPlayer& p, const City& home, std::uint64_t minutes) const {
    // The home city grows the food it eats; Open1602: the aggressor's home may make up the rest
    // from its stock for `minutes`.
    const std::uint8_t food = m_buildings.food_ware();
    const std::uint32_t eaten = demand(home, food);
    const std::uint32_t grown = supply(home, food);
    const std::uint32_t shortfall = eaten > grown ? eaten - grown : 0;
    return home_fed(aggressor(p), shortfall, home.stock(food), minutes);
}

bool Engine::home_fed(bool aggressor, std::uint32_t shortfall, std::uint64_t held, std::uint64_t minutes) noexcept {
    return aggressor ? stock_covers(shortfall, held, minutes) : shortfall == 0;
}

const char* Engine::war_supply_gap(AiPlayer& p, bool raid) {
    // Open1602: an improved computer starts or joins a war only while its own supply holds: its
    // cities make the alcohol and cloth they use, its home city grows the food it eats, and it
    // keeps five times its war reserve in gold. Of the computers that fell into debt on their own
    // in long games, nearly half had started wars with their supply already failing.
    if (!rivals()) {
        return nullptr;
    }
    const City* home = home_city(p);
    if (home == nullptr) {
        return "home missing";
    }
    // Open1602 (docs/industrialist.md): the industrialist rebuilds a lost capital first,
    // then takes revenge.
    if (industrialist(p) && plan_of(p, home->island, home->index).stage < stage::kMain) {
        return "home not rebuilt";
    }
    // Open1602 (lever S): a shortfall of alcohol or cloth the cities' stock covers for a war's
    // shortest span (kPartyRunwayMinutes, its kWarFails looks) does not hold the war back; each
    // look weighs it anew. Of the long passive stretches in gate f32, every one was held back here
    // with full warehouses.
    // A raid still needs two war looks of supplies even on its shorter cash budget.
    const std::uint64_t war_minutes = raid ? 2 * kLookMinutes : kPartyRunwayMinutes;
    // Against an enemy team a full chest goes to war whatever a city lacks: one waited nine hours
    // for alcohol with 200000 gold.
    const bool teams = presses_team_enemy(p) && war_chest(p);
    for (const std::uint8_t w : {ware::kAlcohol, ware::kCloth}) {
        if (teams) {
            break;
        }
        std::uint64_t held = 0;
        for (const City& c : m_world.cities()) {
            held += c.owner == p.player ? c.stock(w) : 0;
        }
        if (!stock_covers(critical_short(p.player, w), held, war_minutes)) {
            return w == ware::kAlcohol ? "alcohol runway" : "cloth runway";
        }
    }
    if (!teams && !home_food_lasts(p, *home, raid ? war_minutes : kAggressorFoodRunwayMinutes)) {
        return "home food";
    }
    if (raid) {
        return nullptr;  // stage_attack budgets deployment separately from reinforcement.
    }
    const WarGold g = war_gold_input(p);
    // Each time the floor alone starts to hold it back (only the log).
    const bool floor_only = !war_gold(g) && g.money < g.reserve && g.net_income >= 0 && ai::war_carried(g);
    if (m_floor_logged.size() <= p.player) {
        m_floor_logged.resize(std::size_t{p.player} + 1, false);
    }
    if (floor_only && !m_floor_logged[p.player]) {
        log(p, "gold blocked by the floor only (cash %lld, floor %lld, net %d)", static_cast<long long>(g.money),
            static_cast<long long>(g.floor), g.net_income);
    }
    m_floor_logged[p.player] = floor_only;
    if (g.money >= g.reserve) {
        return nullptr;
    }
    if (!war_gold(g)) {
        return "landing gold";
    }
    log(p,
        "gold passes by income (cash %lld of %lld, floor %lld = broke line %d + ship %lld, upkeep %d, income %d, net "
        "%d)",
        static_cast<long long>(g.money), static_cast<long long>(g.reserve), static_cast<long long>(g.floor), kBrokeCash,
        static_cast<long long>(g.floor - kBrokeCash), g.military_cost, g.civil_income, g.net_income);
    return nullptr;
}

WarGold Engine::war_gold_input(const AiPlayer& p) const {
    WarGold g;
    g.improved = rivals();
    g.money = army_cash(p);  // the aggressor's colony gold is not the war's
    g.reserve = kWarReserve * kWarSupplyReserve;
    g.pays_upkeep = pays_upkeep(m_world, player(p));
    g.civil_income = civil_income(p);
    g.military_cost = military_cost(p);
    g.arming_budget = arming_budget(p);
    g.net_income = net_income(p);
    g.window = aggressor(p) ? static_cast<std::int64_t>(kAggressorLandingMinutes) : 0;
    g.earned_income = earned_income(p);
    // The floor: the broke line, at which a war that has failed a look ends as soon as its gold
    // falls, and the ship of the first landing when it has none to carry it.
    g.floor = g.reserve;
    const std::int64_t ship = landing_ship_cost(p);
    if (ship >= 0) {
        g.floor = std::min<std::int64_t>(g.reserve, kBrokeCash + ship);
    }
    return g;
}

std::int64_t Engine::landing_ship_cost(const AiPlayer& p) const {
    // An idle armed ship that takes a landing party, by best_armed_ship's test: none to buy.
    for (const Ship& s : m_world.ships()) {
        if (s.owner != p.player || s.sinking || s.trader || s.cart()) {
            continue;
        }
        ShipNote n;  // a ship without a note has no job
        for (const ShipNote& x : p.ships) {
            n = x.id == s.id ? x : n;
        }
        if (takes_landing(p, s, n)) {
            return 0;
        }
    }
    return warship_price(p);
}

std::int64_t Engine::warship_price(const AiPlayer& p) const {
    // The warship its yard builds, at its price; without a yard none (-1).
    if (!p.yard_valid) {
        return -1;
    }
    const bool small = small_yard(p);
    const assets::FigureType* f = m_sim.m_figures->get(figure::ship_figure(figure::kFirstWarship + (small ? 0U : 1U)));
    return f != nullptr ? static_cast<std::int64_t>(f->ship.price) : -1;
}

bool Engine::war_carried(const AiPlayer& p) const {
    // Against an enemy team its gold carries the army too: a rich computer waited for hours beside a
    // last, unguarded city.
    return ai::war_carried(war_gold_input(p)) || (presses_team_enemy(p) && war_chest(p));
}

bool Engine::war_chest(const AiPlayer& p) const {
    const WarGold g = war_gold_input(p);
    const std::int64_t loss = std::max<std::int64_t>(0, std::int64_t{g.military_cost} - g.civil_income);
    return g.money - g.reserve >= loss * kPartyRunwayMinutes;
}

std::uint64_t Engine::war_rest_ms(const AiPlayer& p) const {
    return aggressor(p) ? kAggressorRestMinutes[std::min<std::uint8_t>(difficulty(p.player), 3)] * 60'000 : kWarRestMs;
}

bool Engine::spares(const AiPlayer& p, PlayerId b) const {
    const Player* pl = m_world.player(b);  // ai-view: Regel: public role
    return !team_enemies(m_world, p.player, b) && !m_sim.rules().computer_wars && pl != nullptr &&
           pl->role == PlayerRole::Computer;
}

bool Engine::surprise_target(const AiPlayer& p, PlayerId b) const {
    const Player* pl = m_world.player(b);  // ai-view: Regel: public role, status and faction
    const Diplomacy& d = m_world.diplomacy();
    return b != p.player && pl != nullptr && pl->status == PlayerStatus::Playing && !spares(p, b) &&
           // At peace or already at war (one that declared, or ignores its peace offer): the same
           // rules for either role. On the easiest level a human at peace is spared.
           (pl->role == PlayerRole::Computer ||
            (pl->role == PlayerRole::Human &&
             (difficulty(p.player) != 0 || d.relation(p.player, b).peace != Treaty::Signed))) &&
           m_world.behaviour(*pl) == FactionBehaviour::Settlers && !d.war_barred(p.player, b, now_ms()) &&
           (team_enemies(m_world, p.player, b) ||
            (!appeased_by(p, b) && d.mood(m_world, p.player, b, 0, now_ms(), false) < kAggressorWarMood));
}

bool Engine::aggressor_solvent(const AiPlayer& p) const {
    return army_cash(p) >= kWarReserve && net_income(p) >= 0;
}

std::int64_t Engine::dominance_bonus(const AiPlayer& p, PlayerId b) const {
    // A settler rival above the average known power gets sailing seconds in proportion to its lead
    // over that average: the near radius at a lead of half the average or more, nothing at or
    // below it. Near-equal powers (the known cities are fogged and noisy) get next to nothing, so
    // distance and guards still decide between them.
    std::uint64_t sum = 0;
    std::uint64_t n = 0;
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        const auto o = static_cast<PlayerId>(i);
        const Player& pl = m_world.players()[i];  // ai-view: Regel: public status and faction
        if (o == p.player || pl.status != PlayerStatus::Playing ||
            m_world.behaviour(pl) != FactionBehaviour::Settlers) {
            continue;
        }
        if (const std::uint32_t m = war_measure(p, o); m != 0) {
            sum += m;
            ++n;
        }
    }
    const std::uint64_t power = war_measure(p, b);
    if (n == 0 || power * n <= sum) {
        return 0;
    }
    // r5 gave the known leader all of it however small its lead (power 1056 against 1045: 240 s);
    // r6 scales it by the lead (review of r5, MED-3).
    constexpr std::uint64_t kFullLead = 2;  // the full bonus at a lead of 1/kFullLead of the average
    return static_cast<std::int64_t>(
        std::min<std::uint64_t>(kNearSeconds, kNearSeconds * kFullLead * (power * n - sum) / sum));
}

const char* Engine::raid_stop(const AiPlayer& p, bool staging) const {
    if (!aggressor(p) || player(p).scenario.has(scenario_flag::kPassive) || short_of_gold(p) || player(p).money < 0) {
        return "budget";
    }
    const auto until = p.strategy.raid_until_ms;
    if (until == 0) {
        return nullptr;
    }
    if (now_ms() >= until) {
        return "raid deadline";
    }
    const auto left = until - now_ms();
    // Allow one nearby voyage to gather the party. A funded attack can then use the port.
    if (staging && left <= kWarCheckMs - kNearSeconds * 1000U) {
        return "staging deadline";
    }
    const auto minutes = static_cast<std::int64_t>(1 + (left - 1) / 60'000);
    const auto loss = std::min({0, net_income(p), earned_income(p)});
    return army_cash(p) + loss * minutes < kBrokeCash ? "budget" : nullptr;
}

bool Engine::conquest_ready(AiPlayer& p) {
    const auto counts = army_counts(p.player);
    const Balance& bal = m_world.balance();
    // The aggressor's gold kept for a colony under way is not the war's (army_cash).
    return counts[0] + counts[1] + counts[2] + counts[3] >= bal.ai_war_units &&
           army_cash(p) >= static_cast<std::int64_t>(bal.ai_war_money) && war_supplied(p) && war_carried(p) &&
           (presses_team_enemy(p) || war_settles(settle_room(p), war_colony_affordable(p)));
}

bool Engine::reinforce_port(AiPlayer& p, const City& port) {
    return !p.castles.empty() && aggressor_solvent(p) && expedition_size(p, port, true) < kExpedition &&
           (!pays_upkeep(m_world, player(p)) ||
            may_add_unit(false, army_cash(p), military_cost(p) + unit_upkeep_estimate(p), civil_income(p),
                         arming_budget(p)));
}

void Engine::stage_attack(AiPlayer& p) {
    Strategy& st = p.strategy;
    const auto level = std::min<std::uint8_t>(difficulty(p.player), 3);
    const City* home = staging_city(p);
    const auto stop = [&](const char* reason) {
        if (logging()) {
            log(p, "surprise stop %s", reason);
        }
    };
    const bool rest = st.war_ended_ms != 0 && now_ms() - st.war_ended_ms < war_rest_ms(p);
    if (std::ranges::any_of(
            p.ships, [](const ShipNote& n) { return n.mission == kMissionStage || n.mission == kMissionSurprise; })) {
        stop("mission");
        return;
    }
    if (now_ms() >= st.raid_until_ms) {
        st.raid_until_ms = 0;
    }
    const char* gap = home ? war_supply_gap(p, true) : "port";
    if (gap) {
        stop(rest ? "rest" : gap);
        return;
    }
    const std::int64_t net = std::min(net_income(p), earned_income(p));
    const std::int64_t cash = army_cash(p);
    const bool invest = cash >= 0 && cash + net * 2 * kLookMinutes >= 0 && war_carried(p);
    // An existing party can risk one raid, keeping the emergency and colony reserves intact.
    // After an abort, only a fully funded order may retry within the original window.
    if (!invest && (st.raid_until_ms != 0 || cash + std::min<std::int64_t>(net, 0) * kLookMinutes < kBrokeCash)) {
        stop(rest ? "rest" : "raid budget");
        return;
    }
    // Rest prevents a launch, not replacement of the last party.
    st.war_arming = invest && reinforce_port(p, *home);
    if (rest) {
        stop("rest");
        return;
    }
    if (intruder_strength(p) != 0) {
        stop("defence");
        return;
    }
    const auto ready = expedition_size(p, *home, false);
    Ship* ship = raid_transport(p, ready);
    const auto available = ready + (ship ? soldiers_aboard(*ship) : 0U);
    const auto party = ship ? std::min(available, free_berths(*ship) + soldiers_aboard(*ship)) : 0U;
    if (logging()) {
        log(p, "surprise transport %u aboard %u", ship ? ship->id : 0U, available - ready);
    }
    if (party >= kRaidParty && !aggressor_roll(rng(), now_ms(), p.player, level)) {
        stop("roll");
        return;
    }
    const City* best = nullptr;
    std::int64_t best_score = std::numeric_limits<std::int64_t>::min();
    std::int64_t best_dominance = 0;
    const auto from = city_point(*home);
    // A raid goes for markets only (attack_orders): a rival's outpost without one (a Kontor alone)
    // waits for a conquest, at the landing too (missions: "no market").
    const bool conquest = conquest_ready(p);
    const std::uint32_t own = std::max<std::uint32_t>(1, view(p).strength(p.player));
    for (std::size_t i = 0; i < st.stances.size(); ++i) {
        const auto b = static_cast<PlayerId>(i);
        if (!surprise_target(p, b)) {
            continue;
        }
        const auto cities = view(p).seen_cities(b);
        // Retaliation: a quarter of the near radius for each multiple of its own strength the rival has.
        const std::int64_t retaliation = kNearSeconds / 4 * std::min<std::uint32_t>(4, view(p).threat(b) / own);
        // Dominance: a rival above the average known power is a target worth more (dominance_bonus).
        const std::int64_t dominance = dominance_bonus(p, b);
        // Third-party treaties are private. Use allies' requests and troops seen on foreign islands.
        const bool distracted =
            std::ranges::any_of(
                st.help_asks,
                [&](const auto& h) { return h.first % kHelpKey == b && h.second + kHelpMs > now_ms(); }) ||
            std::ranges::any_of(m_world.cities(), [&](const City& other) {  // ai-view: gesehen: city_known below
                return city_known(p, other) && other.owner != b && view(p).seen_soldiers_on(b, other.island) != 0 &&
                       std::ranges::none_of(cities, [&](const City* mine) { return mine->island == other.island; });
            });
        for (const City* c : cities) {
            const auto travel = sail_seconds(p, from, city_point(*c));
            const auto guards = view(p).seen_soldiers_on(b, c->island);
            if (travel > kNearSeconds || guards >= std::max(kRaidParty, party) || attack_tries(p, *c) >= kAttackTries ||
                attack_targets(*c).empty() || (!conquest && market_count(*c, false) == 0)) {
                continue;
            }
            const bool resource = view(p).grows(c->island, ware::kOre) || view(p).grows(c->island, ware::kGold) ||
                                  view(p).grows(c->island, ware::kSpiceField) ||
                                  view(p).grows(c->island, ware::kTobaccoField);
            // Score in sailing seconds. A resource offsets one guard, distraction half the near radius.
            const std::int64_t score = 40 * static_cast<std::int64_t>(cities.size()) + (resource ? 100 : 0) +
                                       (distracted ? 120 : 0) + std::min(population(*c), 200U) - travel -
                                       100LL * guards - retaliation + dominance;
            if (score > best_score) {
                if (party >= kRaidParty && !surprise_beach(p, *c)) {
                    continue;
                }
                best = c;
                best_score = score;
                best_dominance = dominance;
            }
        }
    }
    if (best == nullptr) {
        stop("target");
        return;
    }
    if (party < kRaidParty) {
        log(p, "surprise war held back: %s (%u available)", available < kRaidParty ? "arming" : "no transport",
            available);
        return;
    }
    log(p, "surprise target city %u/%u of player %u: score %lld, dominance %lld (power %u)", best->island, best->index,
        best->owner, static_cast<long long>(best_score), static_cast<long long>(best_dominance),
        war_measure(p, best->owner));
    start_attack(p, *best, 1, ship);
    if (note(p, ship->id).mission == kMissionStage) {
        st.raid_until_ms = invest ? 0 : now_ms() + kWarCheckMs;
        if (!invest) {
            log(p, "surprise deployment only: free %lld, income %lld", static_cast<long long>(cash),
                static_cast<long long>(net));
        }
    }
}

bool aggressor_roll(Random rng, std::uint64_t now_ms, PlayerId player, std::uint8_t level) noexcept {
    // From a copy of the computers' generator, which stays where it was, mixed with the time and
    // the player: the other computers draw as before.
    Random draw(rng.next() ^ now_ms, player);
    return draw.below(kAggressorWarOdds) <= level;
}

bool war_carried(const WarGold& g) {
    // Open1602: only with an economy that carries the army at war: cities that earn more than they
    // cost, and the army's upkeep within what the war may cost.
    return !g.pays_upkeep || (g.civil_income >= 0 && g.military_cost <= g.arming_budget);
}

bool war_gold(const WarGold& g) {
    // Open1602: below the reserve, a war its income carries: a growing economy spends its income as
    // it comes and kept the gold under the reserve for hours, while a player with an income that
    // pays the army does not wait for a pile of gold first. The same test war_plan makes before it
    // declares (war_carried), so a war passed here is carried there too.
    // Open1602: with gold for the first landing above the line at which the war would end at once,
    // and gold that does not fall: the broke test ends a war with its income below 0 under that line.
    // Open1602: the aggressor counts the income of its landing's first `window` minutes too: its
    // economy spent the gold as it came, and nine in ten of its surprise wars were held back with
    // the floor out of reach in hand alone, the army carried and the income positive. Its war looks
    // still end the war once the gold falls (broke).
    // The window counts the income with the trade (earned_income): purchases that outrun the taxes
    // make the gold fall whatever the cities earn.
    return !g.improved || g.money >= g.reserve ||
           (g.money + std::max<std::int64_t>(g.earned_income, 0) * g.window >= g.floor && g.net_income >= 0 &&
            war_carried(g));
}

void Engine::start_war(AiPlayer& p, PlayerId target) {
    Strategy& st = p.strategy;
    st.war_target = target;
    st.war_since_ms = now_ms();
    st.war_check_ms = now_ms() + kWarCheckMs;
    st.war_fails = 0;
    st.war_measure = war_measure(p, target);
    if (m_world.diplomacy().relation(p.player, target).peace != Treaty::None) {
        DiplomacyOrder o;
        o.player = p.player;
        o.partner = target;
        o.kind = DiplomacyOrder::Kind::Peace;
        o.value = Treaty::None;
        execute(o);
    }
}

std::string Engine::event_text(PlayerId a, PlayerId b) const {
    // For the log: what a remembers of b, as type:value pairs.
    std::string out;
    const std::uint64_t now = now_ms();
    for (const DiplomacyEvent& e : m_world.diplomacy().events(a)) {
        if (e.type == DiplomacyEventType::None || e.partner != b) {
            continue;
        }
        const std::int32_t v = diplomacy_event_value(e.type, now >= e.time_ms ? now - e.time_ms : 0);
        out += (out.empty() ? "" : " ") + std::to_string(static_cast<int>(e.type)) + ":" + std::to_string(v);
    }
    return out.empty() ? "none" : out;
}

void Engine::alliances(AiPlayer& p, std::uint64_t last_look_ms, bool broke) {
    // Alliances with a partner it likes well, two at most; one ends when the mood falls. Attacked,
    // it asks its allies for help; an ally joins a war declared on its partner unless it fights
    // one already, is short of gold or is allied with the enemy too.
    Strategy& st = p.strategy;
    const Diplomacy& d = m_world.diplomacy();
    const std::uint64_t now = now_ms();
    const auto order = [&](PlayerId b, DiplomacyOrder::Kind kind, Treaty value, PlayerId target) {
        DiplomacyOrder o;
        o.player = p.player;
        o.partner = b;
        o.kind = kind;
        o.value = value;
        o.target = target;
        execute(o);
    };
    const auto settler = [&](PlayerId b) {
        const Player* pl = m_world.player(b);
        return pl != nullptr && pl->status == PlayerStatus::Playing &&
               (pl->role == PlayerRole::Human || pl->role == PlayerRole::Computer) &&
               m_world.behaviour(*pl) == FactionBehaviour::Settlers;
    };
    // Whether x declared war on it since its last look and the war goes on. In the very step of that
    // look it saw what the computers before it had declared, not what came after it.
    const auto declared_since = [&](PlayerId x) {
        const Player* pl = m_world.player(x);  // ai-view: Regel: public role
        const bool before = pl != nullptr && pl->role == PlayerRole::Computer && x < p.player;
        return d.relation(p.player, x).peace == Treaty::None &&
               std::ranges::any_of(d.events(p.player), [&](const DiplomacyEvent& e) {
                   return e.type == DiplomacyEventType::WarDeclared && e.partner == x && e.time_ms <= now &&
                          (e.time_ms > last_look_ms || (e.time_ms == last_look_ms && !before));
               });
    };
    // Open1602 (P1.8): whether ally a asked it for help against x within kHelpMs; it knows of its
    // ally's war only from that message, not from the ally's own list of events, nor whether that
    // war still goes on (the diplomacy screen shows a player only its own treaties).
    std::erase_if(st.help_asks, [&](const auto& h) { return h.second + kHelpMs <= now; });
    const auto asked = [&](PlayerId a, PlayerId x) {
        return std::ranges::any_of(st.help_asks,
                                   [&](const auto& h) { return h.first == std::uint32_t{a} * kHelpKey + x; });
    };
    // Its own asks: not to be held against an ally that cannot declare that war, or once peace is offered.
    std::erase_if(st.asks_made, [&](const auto& ask) {
        const auto ally = static_cast<PlayerId>(ask.first / kHelpKey);
        const auto enemy = static_cast<PlayerId>(ask.first % kHelpKey);
        // The ally's answer: whether it is at war with that player, or bound to it by a treaty.
        const bool helped = view(p).ally_fights(ally, enemy);
        if (!d.allied(p.player, ally) || view(p).ally_bound(ally, enemy) ||
            (!helped && d.relation(p.player, enemy).peace != Treaty::None)) {
            return true;
        }
        if (!helped && now < ask.second + kHelpMs) {
            return false;
        }
        log(p, "its ally %u %s against player %u", ally, helped ? "helps" : "does not help", enemy);
        m_world.diplomacy().change_trust(p.player, ally, helped ? kHelpedTrust : kIgnoredTrust);
        return true;
    });
    std::erase_if(st.offers_withdrawn, [&](const auto& w) { return w.second + kOfferPauseMs <= now; });
    const auto withdrawn = [&](PlayerId b) {
        return std::ranges::any_of(st.offers_withdrawn, [&](const auto& w) { return w.first == b; });
    };
    // A human hears why its offer is refused. A computer's offer stands until it is accepted or
    // withdrawn: it would come again at every look.
    const auto refuse = [&](PlayerId b, AllianceRefusal why) {
        const Player* pl = m_world.player(b);
        if (pl == nullptr || pl->role != PlayerRole::Human) {
            return;
        }
        log(p, "refuses the alliance of player %u (reason %u)", b, static_cast<unsigned>(why));
        order(b, DiplomacyOrder::Kind::Alliance, Treaty::None, kNoPlayer);
        DiplomacyNotice n{DiplomacyNotice::Kind::AllianceRefused, b, p.player};
        n.refusal = why;
        m_world.diplomacy().notify(n);
    };
    const std::uint32_t wanted = alliance_trust(m_world);
    const bool resting = st.war_ended_ms != 0 && now - st.war_ended_ms < war_rest_ms(p);
    const std::size_t players = m_world.players().size();
    std::uint32_t allies = 0;
    for (std::size_t bi = 0; bi < players; ++bi) {
        allies += d.allied(p.player, static_cast<PlayerId>(bi)) ? 1U : 0U;
    }
    for (std::size_t bi = 0; bi < players; ++bi) {
        const auto b = static_cast<PlayerId>(bi);
        if (b == p.player || !settler(b) || teams_bind(m_world, p.player, b)) {
            continue;  // the treaties of fixed teams stay as they are
        }
        const Relation& rel = d.relation(p.player, b);
        const std::int32_t mood = regard(p, b);
        // Gold buys no alliance, so that nobody pays for a look at an ally's island and attacks it.
        const std::int32_t unpaid = regard(p, b, false);
        switch (rel.alliance) {
            case Treaty::Signed:
                if (mood < kAllianceEndMood || st.war_target == b || rel.trust < wanted / 2) {
                    log(p, "ends the alliance with player %u (mood %d, damage %u, tribute %u, events %s)", b, mood,
                        rel.damage, rel.tribute, event_text(p.player, b).c_str());
                    order(b, DiplomacyOrder::Kind::Alliance, Treaty::None, kNoPlayer);
                    --allies;
                }
                break;
            case Treaty::Offered:
                // As an alliance ends, and at once when the other breaks its word.
                if (mood < kAllianceEndMood || st.war_target == b || rel.trust < wanted / 2 || d.word_broken(b, now)) {
                    log(p, "withdraws its alliance offer to player %u (mood %d)", b, mood);
                    order(b, DiplomacyOrder::Kind::Alliance, Treaty::None, kNoPlayer);
                    st.offers_withdrawn.emplace_back(b, now);
                }
                break;
            case Treaty::Received:
                if (d.word_broken(b, now)) {
                    refuse(b, AllianceRefusal::Word);
                } else if (std::ranges::any_of(st.help_asks, [&](const auto& h) {
                               return h.first % kHelpKey == b &&
                                      d.allied(p.player, static_cast<PlayerId>(h.first / kHelpKey));
                           })) {
                    refuse(b, AllianceRefusal::Enemy);
                } else if (allies >= kMaxAllies) {
                    refuse(b, AllianceRefusal::Allies);
                } else if (rel.trust < wanted) {
                    refuse(b, AllianceRefusal::Trust);
                } else if (unpaid < kAllianceMood / 2 || st.war_target == b) {
                    refuse(b, mood >= kAllianceMood / 2 && st.war_target != b ? AllianceRefusal::Gold
                                                                              : AllianceRefusal::Mood);
                } else {
                    log(p, "accepts an alliance with player %u (mood %d)", b, unpaid);
                    order(b, DiplomacyOrder::Kind::Alliance, Treaty::Signed, kNoPlayer);
                    ++allies;
                }
                break;
            case Treaty::None:
                if (allies < kMaxAllies && stance_of(p, b) == stance::kPartner && unpaid >= kAllianceMood &&
                    rel.trust >= wanted && !d.word_broken(b, now) && rel.peace == Treaty::Signed &&
                    st.war_target != b && !withdrawn(b)) {
                    log(p, "offers an alliance to player %u (mood %d)", b, unpaid);
                    order(b, DiplomacyOrder::Kind::Alliance, Treaty::Offered, kNoPlayer);
                }
                break;
        }
    }
    for (std::size_t ai = 0; ai < players; ++ai) {
        const auto a = static_cast<PlayerId>(ai);
        if (!d.allied(p.player, a)) {
            continue;
        }
        for (std::size_t xi = 0; xi < players; ++xi) {
            const auto x = static_cast<PlayerId>(xi);
            if (x == p.player || x == a || !settler(x)) {
                continue;
            }
            // Attacked since its last look: it asks each ally once.
            if (declared_since(x)) {
                log(p, "asks its ally %u for help against player %u", a, x);
                order(a, DiplomacyOrder::Kind::AskHelp, Treaty::None, x);
                st.asks_made.emplace_back(std::uint32_t{a} * kHelpKey + x, now);
            }
            // Its ally was attacked within the last half hour: it joins that war, unless it rests
            // after a war of its own (as before a war plan).
            // The industrialist stays neutral (docs/industrialist.md): it fights only for a
            // reason of its own, which its war plan weighs without the ally.
            if (industrialist(p)) {
                continue;
            }
            // Not on a player that appeased it while its peace offer waits.
            if (aggressor(p)) {
                const Player* xp = m_world.player(x);  // ai-view: Regel: public role
                if (player(p).scenario.has(scenario_flag::kPassive) || xp == nullptr ||
                    (difficulty(p.player) == 0 && xp->role == PlayerRole::Human)) {
                    continue;
                }
            }
            if (st.war_target == kNoPlayer && !broke && !resting && !spares(p, x) && !d.war_barred(p.player, x, now) &&
                !appeased_by(p, x) && d.relation(p.player, x).peace != Treaty::None && asked(a, x) && war_supplied(p)) {
                log(p, "joins its ally %u in the war on player %u", a, x);
                start_war(p, x);
            }
        }
    }
}

}  // namespace o1602::sim::ai
