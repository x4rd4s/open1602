// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's settings and clocks: RULE, WRLD and EPOC.
#include <algorithm>
#include <array>
#include <iterator>
#include <utility>
#include <vector>

#include "section_io.hpp"

#include "o1602/sim/limits.hpp"
#include "o1602/sim/original_limits.hpp"
#include "o1602/sim/simulation.hpp"

namespace o1602::sim::save {

namespace {

// Keys of the rules (RULE): a key per setting, so settings can be added and old files keep theirs.
enum RuleKey : std::uint16_t {
    kRefund = 1,
    kRefundPercent = 2,
    kMaxShips = 3,
    kGuaranteeResources = 4,
    kMaxGameSpeed = 5,
    kDroughts = 6,
    kVolcanoRule = 7,
    kTraderPrices = 8,
    kMaxArmy = 9,
    kClassicAi = 10,
    kPirateRule = 23,
    kPirateNests = 24,
    kTraderReach = 25,
    kEndlessVeins = 26,  // 1: OreVeins::Endless
    kReveal = 27,        // 2: Reveal::All (Original has none; 1, the towns of players, is now Original)
    kRevisedBread = 28,
    kOreVeins = 29,  // OreVeins::Finite (Endless keeps the old key, Game has none)
    kComputerPlayers = 30,
    // The bugs of the original brought back (OriginalBugs; classic_ai has kClassicAi).
    kBugGallows = 31,
    kBugFireRisk = 32,
    kBugRobberVictims = 33,
    kBugRobberFlight = 34,
    kBugGoldsheep = 35,
    kBugBuildingRadius = 36,
    kBugInfertileFields = 37,
    kBugRemoteTrade = 38,
    kBugRemoteRepair = 39,
    kBugSmallYardWarships = 40,
    kRevealNone = 41,       // 1: Reveal::None, under its own key so older versions read the original's way
    kNoShipPurchases = 42,  // 1: the computers buy no ships (Rules::computers_buy_ships off)
    kBugNativeLand = 43,
    kOneCart = 44,          // 1: one trade cart per player and island (Rules::more_carts off)
    kFertileFields = 45,    // 1: poor ground takes nothing from a field (Rules::fertile_fields)
    kMoving = 46,           // Rules::moving other than Moving::Free
    kClimateCrops = 47,     // 1: every island grew its climate's crops fully (Rules::climate_crops)
    kBigOreVeins = 48,      // 1: every iron vein was a big one at the start (Rules::big_ore_veins)
    kWiderHunting = 49,     // 1: the hunter's hut reaches further (Rules::wider_hunting)
    kCheats = 50,           // Rules::cheats (Code when missing)
    kPlagues = 51,          // Rules::plagues, when not the original's
    kFires = 52,            // Rules::fires, when not the original's
    kRareEruptions = 53,    // 1: Volcanoes::Rare, under its own key so older versions read the game's way
    kEventSpeed = 54,       // no longer read: the speed at events became an option of each computer
    kShipHolds = 55,        // 1: the large merchant ship has 8 holds, the warship 6 (Rules::large_ship_holds)
    kRevealResources = 56,  // 1: every island explored by everyone from the start (Rules::reveal_resources)
    kComputerCities = 57,   // Rules::computer_cities other than Scaled
    kBugLandBehindWalls = 58,
    kBugShipShotsThroughWalls = 59,  // no longer read: ships always need a line of fire, as in the original
    kCitiesPerIsland = 60,
    kBugTowersNearEnemies = 61,  // Rules::cities_per_island other than the original's 7 (7 when missing)
    kMapVisibility = 62,         // Rules::map_visibility other than MapVisibility::All
    kMoreKontors = 63,           // 1: a city may have further Kontors (Rules::more_kontors)
    kAggressors = 64,            // 1: improved computers can be dealt the aggressor (Rules::aggressors)
    kFireOverAtTowers = 65,      // 1: soldiers shoot at towers over buildings (Rules::fire_over_at_towers)
    kStrickenStay = 66,          // 1: burning and plague-struck buildings cannot be demolished (Rules::stricken_stay)
    kNoComputerWars = 67,        // 1: computers start no war on each other (Rules::computer_wars off)
    kWarshipTroops = 68,         // 1: a warship's hold takes two units (Rules::warship_troops)
    kIndustrialists = 69,        // 1: improved computers can be dealt the industrialist (Rules::industrialists)
    // The victory conditions (VictoryConditions).
    kWinInhabitants = 11,
    kWinResidentClass = 12,
    kWinClassInhabitants = 13,
    kWinMoney = 14,
    kWinBalance = 15,
    kWinEliminate = 16,
    kWinIslandsPercent = 17,
    kWinScore = 18,
    kWinMonument = 19,
    kWinTimeLimit = 20,
    kWinAll = 21,
    kWinComputers = 22,
};

/// The keys of the bugs, written only when one is brought back.
constexpr std::pair<RuleKey, bool OriginalBugs::*> kBugKeys[] = {
    {kBugGallows, &OriginalBugs::gallows},
    {kBugFireRisk, &OriginalBugs::fire_risk},
    {kBugRobberVictims, &OriginalBugs::robber_victims},
    {kBugRobberFlight, &OriginalBugs::robber_flight},
    {kBugGoldsheep, &OriginalBugs::goldsheep},
    {kBugBuildingRadius, &OriginalBugs::building_radius},
    {kBugInfertileFields, &OriginalBugs::infertile_fields},
    {kBugRemoteTrade, &OriginalBugs::remote_trade},
    {kBugRemoteRepair, &OriginalBugs::remote_repair},
    {kBugSmallYardWarships, &OriginalBugs::small_yard_warships},
    {kBugNativeLand, &OriginalBugs::native_land},
    {kBugLandBehindWalls, &OriginalBugs::land_behind_walls},
    {kBugTowersNearEnemies, &OriginalBugs::towers_near_enemies},
};
static_assert(std::size(kBugKeys) + 1 == std::size(OriginalBugs::kAll), "every bug but classic_ai has a key");

template <class A, class R>
void io_random(A& a, R& r) {
    std::uint64_t state = r.state();
    std::uint64_t increment = r.increment();
    a.u64(state);
    a.u64(increment);
    if constexpr (A::kReading) {
        r = Random::from_state(state, increment);
    }
}

template <class A, class W>
void io_world(A& a, W& w) {
    a.u64(w.time_ms);
    if constexpr (A::kReading) {
        if (w.time_ms % Simulation::kTickMs != 0) {
            a.fail();  // game time moves in ticks of 50 ms; the 5 s steps (diplomacy, players) rely on it
        }
    }
    a.u32(w.city_name_index);
    a.u8(w.settings.difficulty);
    a.u32(w.settings.flags);
    a.u64(w.next_drought_ms);
    // The drought seed: whether there is one, and its value (0 without one).
    bool seeded = w.drought_seed.has_value();
    std::uint8_t seed = w.drought_seed.value_or(0);
    a.boolean(seeded);
    a.u8(seed);
    if constexpr (A::kReading) {
        if (seeded) {
            w.drought_seed = seed;
        }
    }
    a.list(w.randoms, 16, [&](auto& r) { io_random(a, r); });
    for (std::size_t g = 0; g < HouseClocks::kGroups; ++g) {
        a.u32(w.house_clocks.time_ms[g]);
        a.u8(w.house_clocks.epoch[g]);
    }
    for (std::size_t c = 0; c < GrowthState::kClasses; ++c) {
        a.u32(w.growth_ms[c]);
        a.u8(w.growth_counter[c]);
    }
    a.u32(w.next_disaster_id);
}

template <class A, class E>
void io_epochs(A& a, E& e, std::uint16_t version) {
    a.u8_masked(e.phase, 7U);
    a.list(e.islands, version >= kWideEpochs ? 3 : 2, [&](auto& item) {
        if (version >= kWideEpochs) {
            a.u16(item.first);  // island number
        } else {
            a.u8(item.first);
        }
        a.u8_masked(item.second, 7U);
    });
}

}  // namespace

// RULE is a list of keys and values rather than a record: the reader keeps a setting of a later
// version out (unknown key) and clamps the values into what the setting allows.
void write_rules(Writer& out, const Rules& r) {
    // Room for every key up front: the optional ones below then never reallocate (GCC 13 also
    // misreads that reallocation as an overflow).
    std::vector<std::pair<RuleKey, std::uint32_t>> values;
    values.reserve(80);
    const std::pair<RuleKey, std::uint32_t> always[] = {
        {kRefund, static_cast<std::uint32_t>(r.demolish_refund)},
        {kRefundPercent, r.refund_percent},
        {kMaxShips, r.max_ships_per_player},
        {kGuaranteeResources, r.guarantee_resources ? 1U : 0U},
        {kMaxGameSpeed, r.max_game_speed},
        {kDroughts, static_cast<std::uint32_t>(r.droughts)},
        {kVolcanoRule, static_cast<std::uint32_t>(r.volcanoes == Volcanoes::Rare ? Volcanoes::Game : r.volcanoes)},
        {kTraderPrices, static_cast<std::uint32_t>(r.trader_prices)},
        {kMaxArmy, r.max_army},
        {kClassicAi, r.bugs.classic_ai ? 1U : 0U},
    };
    values.assign(std::begin(always), std::end(always));
    // The pirates only when they differ from the game's setting: a game without the choice keeps
    // the bytes of the versions before it.
    if (r.pirates != Pirates::Game) {
        values.emplace_back(kPirateRule, static_cast<std::uint32_t>(r.pirates));
    }
    // The pirate nests only when they are not one for every four players: up to four players that
    // is the original, so older games keep their bytes.
    if (r.pirate_nests != PirateNests::Scaled) {
        values.emplace_back(kPirateNests, static_cast<std::uint32_t>(r.pirate_nests));
    }
    // The trader's reach likewise only when it is the original's.
    if (r.trader_reach != TraderReach::Scaled) {
        values.emplace_back(kTraderReach, static_cast<std::uint32_t>(r.trader_reach));
    }
    // The large veins only when they do not follow the game; endless as the versions before wrote it.
    // Their games without the key had finite veins, which now follow the game's settings instead.
    if (r.ore_veins == OreVeins::Endless) {
        values.emplace_back(kEndlessVeins, 1U);
    } else if (r.ore_veins == OreVeins::Finite) {
        values.emplace_back(kOreVeins, static_cast<std::uint32_t>(r.ore_veins));
    }
    // The computer opponents only when they do not follow the game.
    if (r.computer_players != Computers::Game) {
        values.emplace_back(kComputerPlayers, static_cast<std::uint32_t>(r.computer_players));
    }
    // The revised bread chain only when it is on: the games of the versions before it, which have no
    // key, played the original's chain (read_rules).
    if (r.revised_bread) {
        values.emplace_back(kRevisedBread, 1U);
    }
    // The computers' purchases of ships only when off: on is Open1602's way.
    if (!r.computers_buy_ships) {
        values.emplace_back(kNoShipPurchases, 1U);
    }
    // The wars among computers likewise; the original's computers wage none, whatever it says (read_rules).
    if (!r.computer_wars && !r.bugs.classic_ai) {
        values.emplace_back(kNoComputerWars, 1U);
    }
    // The computers' cities only when as in the original: scaled is Open1602's way.
    if (r.computer_cities != ComputerCities::Scaled) {
        values.emplace_back(kComputerCities, static_cast<std::uint32_t>(r.computer_cities));
    }
    // The cities of an island only when not the original's: the games of the versions before the
    // setting, which have no key, kept to it (read_rules).
    if (r.cities_per_island != original::kMaxCitiesPerIsland) {
        values.emplace_back(kCitiesPerIsland, r.cities_per_island);
    }
    // One trade cart per island only when so: more is Open1602's way.
    if (!r.more_carts) {
        values.emplace_back(kOneCart, 1U);
    }
    // Every field bearing only when so: the original's way keeps the bytes.
    if (r.fertile_fields) {
        values.emplace_back(kFertileFields, 1U);
    }
    // Moving buildings only when not free, which is Open1602's way.
    if (r.moving != Moving::Free) {
        values.emplace_back(kMoving, static_cast<std::uint32_t>(r.moving));
    }
    if (r.climate_crops) {
        values.emplace_back(kClimateCrops, 1U);
    }
    if (r.big_ore_veins) {
        values.emplace_back(kBigOreVeins, 1U);
    }
    // Further Kontors only when so: the original's one Kontor per city keeps the bytes.
    if (r.more_kontors) {
        values.emplace_back(kMoreKontors, 1U);
    }
    if (r.fire_over_at_towers) {
        values.emplace_back(kFireOverAtTowers, 1U);
    }
    if (r.stricken_stay) {
        values.emplace_back(kStrickenStay, 1U);
    }
    if (r.reveal_resources) {
        values.emplace_back(kRevealResources, 1U);
    }
    if (r.map_visibility != MapVisibility::All) {
        values.emplace_back(kMapVisibility, static_cast<std::uint32_t>(r.map_visibility));
    }
    if (r.cheats != Cheats::Code) {
        values.emplace_back(kCheats, static_cast<std::uint32_t>(r.cheats));
    }
    if (r.wider_hunting) {
        values.emplace_back(kWiderHunting, 1U);
    }
    if (r.large_ship_holds) {
        values.emplace_back(kShipHolds, 1U);
    }
    if (r.warship_troops) {
        values.emplace_back(kWarshipTroops, 1U);
    }
    // The aggressor only when it can be dealt: the games of the versions before it, which have no
    // key, dealt three characters (read_rules); the original's computers have no character, so a
    // classic game keeps its bytes whatever the setting says.
    if (r.aggressors && !r.bugs.classic_ai) {
        values.emplace_back(kAggressors, 1U);
    }
    if (r.industrialists && !r.bugs.classic_ai) {
        values.emplace_back(kIndustrialists, 1U);
    }
    // Rarer eruptions and outbreaks only when not the original's: the original's way keeps the
    // bytes.
    if (r.volcanoes == Volcanoes::Rare) {
        values.emplace_back(kRareEruptions, 1U);
    }
    if (r.plagues != Outbreaks::Original) {
        values.emplace_back(kPlagues, static_cast<std::uint32_t>(r.plagues));
    }
    if (r.fires != Outbreaks::Original) {
        values.emplace_back(kFires, static_cast<std::uint32_t>(r.fires));
    }
    // The towns shown from the start only when there are any: the original's way keeps the bytes.
    if (r.reveal == Reveal::All) {
        values.emplace_back(kReveal, 2U);
    } else if (r.reveal == Reveal::None) {
        values.emplace_back(kRevealNone, 1U);
    }
    // A bug of the original only when it is brought back: fixed is Open1602's way, which the
    // versions before them played.
    for (const auto& [key, bug] : kBugKeys) {
        if (r.bugs.*bug) {
            values.emplace_back(key, 1U);
        }
    }
    // The victory conditions only when there are any: a game without them keeps the bytes of the
    // versions before them.
    if (const VictoryConditions& v = r.victory; v != VictoryConditions{}) {
        const std::pair<RuleKey, std::uint32_t> wins[] = {
            {kWinInhabitants, v.inhabitants},
            {kWinResidentClass, v.resident_class},
            {kWinClassInhabitants, v.class_inhabitants},
            {kWinMoney, v.money},
            {kWinBalance, v.balance},
            {kWinEliminate, v.eliminate ? 1U : 0U},
            {kWinIslandsPercent, v.islands_percent},
            {kWinScore, v.score},
            {kWinMonument, static_cast<std::uint32_t>(v.monument)},
            {kWinTimeLimit, v.time_limit_minutes},
            {kWinAll, v.all ? 1U : 0U},
            {kWinComputers, v.computers ? 1U : 0U},
        };
        values.insert(values.end(), std::begin(wins), std::end(wins));
    }
    out.list(values, 6, [&](const auto& item) {
        out.u16(item.first);
        out.u32(item.second);
    });
}

Rules read_rules(Reader& in) {
    Rules r;
    // Without its key a game plays the original's bread chain, as the versions before the key did.
    r.revised_bread = false;
    r.wider_hunting = false;                              // the same for the hunter's hut
    r.large_ship_holds = false;                           // and for the large ships' holds
    r.warship_troops = false;                             // and for the units in a warship's hold
    r.aggressors = false;                                 // and for the computers' characters
    r.cities_per_island = original::kMaxCitiesPerIsland;  // and for the cities of an island
    bool rare_eruptions = false;                          // applies to the game's way only, whichever key comes first
    const std::uint32_t n = in.in().count(6);
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint16_t key = in.in().u16();
        const std::uint32_t v = in.in().u32();
        switch (key) {
            case kRefund:
                r.demolish_refund = static_cast<Refund>(std::min<std::uint32_t>(v, 2));
                break;
            case kRefundPercent:
                r.refund_percent = static_cast<std::uint8_t>(std::min<std::uint32_t>(v, 100));
                break;
            case kMaxShips:
                r.max_ships_per_player = v;
                break;
            case kGuaranteeResources:
                r.guarantee_resources = v != 0;
                break;
            case kMaxGameSpeed:
                r.max_game_speed = v;
                break;
            case kDroughts:
                r.droughts = static_cast<Droughts>(std::min<std::uint32_t>(v, 4));
                break;
            case kVolcanoRule:
                r.volcanoes = static_cast<Volcanoes>(std::min<std::uint32_t>(v, 2));
                break;
            case kTraderPrices:
                r.trader_prices = static_cast<TraderPrices>(std::min<std::uint32_t>(v, 1));
                break;
            case kMaxArmy:
                r.max_army = v;
                break;
            case kPirateRule:
                r.pirates = static_cast<Pirates>(std::min<std::uint32_t>(v, 2));
                break;
            case kPirateNests:
                r.pirate_nests = static_cast<PirateNests>(std::min<std::uint32_t>(v, 1));
                break;
            case kTraderReach:
                r.trader_reach = static_cast<TraderReach>(std::min<std::uint32_t>(v, 1));
                break;
            case kEndlessVeins:
                r.ore_veins = v != 0 ? OreVeins::Endless : OreVeins::Game;
                break;
            case kOreVeins:
                r.ore_veins = static_cast<OreVeins>(std::min<std::uint32_t>(v, 2));
                break;
            case kComputerPlayers:
                r.computer_players = static_cast<Computers>(std::min<std::uint32_t>(v, 2));
                break;
            case kRevisedBread:
                r.revised_bread = v != 0;
                break;
            case kClassicAi:
                r.bugs.classic_ai = v != 0;
                break;
            case kBugGallows:
            case kBugFireRisk:
            case kBugRobberVictims:
            case kBugRobberFlight:
            case kBugGoldsheep:
            case kBugBuildingRadius:
            case kBugInfertileFields:
            case kBugRemoteTrade:
            case kBugRemoteRepair:
            case kBugSmallYardWarships:
            case kBugNativeLand:
            case kBugLandBehindWalls:
            case kBugTowersNearEnemies:
                for (const auto& [k, bug] : kBugKeys) {
                    if (k == key) {
                        r.bugs.*bug = v != 0;
                    }
                }
                break;
            case kReveal:
                r.reveal = v >= 2 ? Reveal::All : Reveal::Original;
                break;
            case kRevealNone:
                if (v != 0) {
                    r.reveal = Reveal::None;
                }
                break;
            case kNoShipPurchases:
                r.computers_buy_ships = v == 0;
                break;
            case kNoComputerWars:
                r.computer_wars = v == 0;
                break;
            case kComputerCities:
                r.computer_cities = v == 0 ? ComputerCities::Original : ComputerCities::Scaled;
                break;
            case kCitiesPerIsland:
                r.cities_per_island = std::clamp<std::uint32_t>(v, 1, kMaxCitiesPerIsland);
                break;
            case kOneCart:
                r.more_carts = v == 0;
                break;
            case kFertileFields:
                r.fertile_fields = v != 0;
                break;
            case kMoving:
                r.moving = static_cast<Moving>(std::min<std::uint32_t>(v, static_cast<std::uint32_t>(Moving::Off)));
                break;
            case kClimateCrops:
                r.climate_crops = v != 0;
                break;
            case kBigOreVeins:
                r.big_ore_veins = v != 0;
                break;
            case kMoreKontors:
                r.more_kontors = v != 0;
                break;
            case kFireOverAtTowers:
                r.fire_over_at_towers = v != 0;
                break;
            case kStrickenStay:
                r.stricken_stay = v != 0;
                break;
            case kRevealResources:
                r.reveal_resources = v != 0;
                break;
            case kMapVisibility:
                r.map_visibility = v <= static_cast<std::uint32_t>(MapVisibility::MapFog)
                                       ? static_cast<MapVisibility>(v)
                                       : MapVisibility::All;
                break;
            case kCheats:
                r.cheats = v <= static_cast<std::uint32_t>(Cheats::Off) ? static_cast<Cheats>(v) : Cheats::Code;
                break;
            case kWiderHunting:
                r.wider_hunting = v != 0;
                break;
            case kShipHolds:
                r.large_ship_holds = v != 0;
                break;
            case kWarshipTroops:
                r.warship_troops = v != 0;
                break;
            case kAggressors:
                r.aggressors = v != 0;
                break;
            case kIndustrialists:
                r.industrialists = v != 0;
                break;
            case kRareEruptions:
                rare_eruptions = v != 0;
                break;
            case kPlagues:
                r.plagues = static_cast<Outbreaks>(std::min<std::uint32_t>(v, 2));
                break;
            case kFires:
                r.fires = static_cast<Outbreaks>(std::min<std::uint32_t>(v, 2));
                break;
            case kWinInhabitants:
                r.victory.inhabitants = v;
                break;
            case kWinResidentClass:
                r.victory.resident_class = static_cast<std::uint8_t>(std::min<std::uint32_t>(v, 4));
                break;
            case kWinClassInhabitants:
                r.victory.class_inhabitants = v;
                break;
            case kWinMoney:
                r.victory.money = v;
                break;
            case kWinBalance:
                r.victory.balance = v;
                break;
            case kWinEliminate:
                r.victory.eliminate = v != 0;
                break;
            case kWinIslandsPercent:
                r.victory.islands_percent = static_cast<std::uint8_t>(std::min<std::uint32_t>(v, 100));
                break;
            case kWinScore:
                r.victory.score = v;
                break;
            case kWinMonument:
                r.victory.monument = static_cast<Monument>(std::min<std::uint32_t>(v, 3));
                break;
            case kWinTimeLimit:
                r.victory.time_limit_minutes = v;
                break;
            case kWinAll:
                r.victory.all = v != 0;
                break;
            case kWinComputers:
                r.victory.computers = v != 0;
                break;
            default:
                break;  // a setting of a later version
        }
    }
    if (rare_eruptions && r.volcanoes == Volcanoes::Game) {
        r.volcanoes = Volcanoes::Rare;
    }
    if (r.bugs.classic_ai) {
        r.computer_wars = false;  // the original's computers wage none (Rules::original), key or not
    }
    return r;
}

void write_world(Writer& out, const World& w) {
    Decoded::WorldPart part;
    part.time_ms = w.time_ms();
    part.city_name_index = w.city_name_index();
    part.settings = w.game_settings();
    part.next_drought_ms = w.next_drought_ms();
    part.drought_seed = w.drought_seed();
    for (std::size_t s = 0; s < static_cast<std::size_t>(RandomStream::Count); ++s) {
        part.randoms.push_back(w.random(static_cast<RandomStream>(s)));
    }
    part.house_clocks = w.house_clocks();
    part.growth_ms = w.growth().time_ms;
    part.growth_counter = w.growth().counter;
    part.next_disaster_id = w.peek_disaster_id();
    io_world(out, std::as_const(part));
}

Decoded::WorldPart read_world(Reader& in) {
    Decoded::WorldPart part;
    io_world(in, part);
    return part;
}

std::uint16_t epochs_version(const World& w) {
    return std::ranges::any_of(w.islands(), [](const WorldIsland& i) { return i.header.number > 0xFF; })
               ? kWideEpochs
               : std::uint16_t{1};
}

void write_epochs(Writer& out, const World& w, std::uint16_t version) {
    Decoded::EpochPart part;
    part.phase = w.island_phase();
    for (const WorldIsland& i : w.islands()) {
        part.islands.emplace_back(i.header.number, i.last_phase);
    }
    io_epochs(out, std::as_const(part), version);
}

Decoded::EpochPart read_epochs(Reader& in, std::uint16_t version) {
    Decoded::EpochPart part;
    io_epochs(in, part, version);
    return part;
}

}  // namespace o1602::sim::save
