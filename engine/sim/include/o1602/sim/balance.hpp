// SPDX-License-Identifier: GPL-3.0-or-later
//
// Values of the game's balance that a content package may change (MD-9, ADR 0007: a mod changes
// data instead of code; docs/modding/balance.md). The defaults are the original's. A game keeps
// the values it started with: they are saved with it (section BALA, only when they differ), so a
// running game and every computer of a multiplayer game play with the host's.
//
// Values of the original's buildings and figures change too (buildings.toml, figures.toml, and the
// buildings' tables of balance.toml): a game keeps them in the sections BLDV and FIGV and plays with
// building and figure tables changed by them (apply_building_values, apply_figure_values).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "o1602/sim/climates.hpp"
#include "o1602/sim/computer_orders.hpp"
#include "o1602/sim/computer_slots.hpp"

namespace o1602::assets {
class BuildingTable;
class FigureTable;
struct OwnBuilding;
struct OwnFigure;
struct ResidentClass;
struct InfraLevel;
}  // namespace o1602::assets

namespace o1602::sim {

struct Rules;

/// A value of a building that a package may change (balance.toml, a table ["anno1602:<Id>"]).
enum class BuildingField : std::uint8_t {
    Produce,       ///< Prodmenge: t made per cycle
    Raw,           ///< Rohmenge: t of raw material per cycle
    Raw2,          ///< Workmenge: t of the second raw material per cycle
    Interval,      ///< Interval: game seconds per cycle
    MaxStock,      ///< Maxlager: t the building holds until it is collected
    RunningCost,   ///< Kosten: gold per minute while switched on
    IdleCost,      ///< Kosten, second value: gold per minute while switched off
    BuildMoney,    ///< HAUS_BAUKOST Money
    BuildTools,    ///< HAUS_BAUKOST Werkzeug, t
    BuildWood,     ///< HAUS_BAUKOST Holz, t
    BuildBricks,   ///< HAUS_BAUKOST Ziegel, t
    BuildCannons,  ///< HAUS_BAUKOST Kanon, t
    Radius,        ///< HAUS_PRODTYP Radius: tiles its carriers and workers reach
    Workers,       ///< HAUS_PRODTYP Arbeiter: workers of the city statistics
    MaxIdle,       ///< HAUS_PRODTYP Maxnorohst: cycles without raw material until it reports a shortage
    Health,        ///< Maxenergy: hit points against attacks (0: the first hit destroys it)
};

/// A value of a figure that a package may change (figures.toml, a table ["anno1602:<Number>"]).
enum class FigureField : std::uint8_t {
    Speed,     ///< Speed: walking or sailing speed, the number of figuren.cod
    MaxCarry,  ///< Maxtrag: t a carrier or cart takes at once
    WorkTime,  ///< Worktime: milliseconds of one work step
    Health,    ///< Maxenergy: hit points of a soldier or ship
    Hit,       ///< Hitpoint: damage of one blow or shot
    Range,     ///< Shotradius: tiles a shot reaches
    ShotTime,  ///< Shottime: milliseconds between two shots of a ship, from shot to hit for a soldier
    Cannons,   ///< Maxkanon: cannons a ship carries at most
    Price,     ///< Preis: what a ship is worth
    Material,  ///< Rohmenge: t of material a shipyard builds the ship from, of weapons a castle needs for the unit
    Holds,     ///< Maxware: cargo holds of 50 t a ship has
    /// Open1602: how much a full load slows a ship, in percent of the original's (100: half the
    /// speed when full, 0: as fast as empty).
    LoadSlowdown,
    UnitsPerHold,  ///< Open1602: units of one type a hold of a ship takes
};

/// A changed value of a figure, in the units of figures.toml.
struct FigureValue {
    std::uint32_t number = 0;  ///< FIGUR Nummer of figuren.cod
    FigureField field = FigureField::Speed;
    std::uint32_t value = 0;
    friend bool operator==(const FigureValue&, const FigureValue&) = default;
};

/// A changed value of a building, in the units of balance.toml (tons, seconds, gold).
struct BuildingValue {
    std::uint32_t id = 0;  ///< HAUS Id of haeuser.cod
    BuildingField field = BuildingField::Produce;
    std::uint32_t value = 0;

    friend bool operator==(const BuildingValue&, const BuildingValue&) = default;
};

struct Balance {
    std::uint32_t trader_max_held = 50;     ///< t of a ware the free trader holds at most
    std::uint32_t trader_max_buy = 10;      ///< t of a ware he buys at most in one visit
    std::uint32_t trader_restock_s = 60;    ///< seconds until he takes on tools or ore again (S-078)
    std::uint32_t castle_interval_s = 10;   ///< seconds of a castle's training step (11 when idle)
    std::uint32_t castle_unload_range = 6;  ///< tiles from a ship where soldiers land
    std::uint32_t fire_spread = 19;         ///< chance of 128 per epoch that a fire spreads
    std::uint32_t plague_radius = 4;        ///< tiles a plague reaches to infect a neighbour
    /// What the computer players get from nowhere, on every difficulty (the original's
    /// cheats). Money below the first value of a pair gets the second; goods in tons.
    std::uint32_t ai_steady_below = 3791;  ///< task 5's steady money
    std::uint32_t ai_steady_money = 379;
    std::uint32_t ai_founding_below = 500;  ///< a founding
    std::uint32_t ai_founding_money = 799;
    std::uint32_t ai_founding_bricks = 8;        ///< t of bricks into a new city
    std::uint32_t ai_subsidy_poor_below = 4733;  ///< a computer that is behind
    std::uint32_t ai_subsidy_poor_money = 797;
    std::uint32_t ai_subsidy_below = 9376;  ///< from the settlers on
    std::uint32_t ai_subsidy_money = 1793;
    std::uint32_t ai_subsidy_wood = 7;        ///< t of wood while the stock is below as much
    std::uint32_t ai_subsidy_tools = 3;       ///< t of tools while the stock is below as much
    std::uint32_t ai_colony_wood_below = 19;  ///< the colony subsidy, one good per call
    std::uint32_t ai_colony_wood = 13;
    std::uint32_t ai_colony_tools_below = 15;
    std::uint32_t ai_colony_tools = 9;
    std::uint32_t ai_colony_food_below = 19;
    std::uint32_t ai_colony_food = 9;
    std::uint32_t ai_colony_bricks_below = 19;
    std::uint32_t ai_colony_bricks = 9;
    /// When a computer's city moves on to its next stage ([computer_stages].md task 5):
    /// inhabitants of a class and the classes above it, gold, tiles of free land, houses, seconds.
    std::uint32_t ai_pioneers_inhabitants = 2;   ///< a city founded moves on to the pioneers with this many inhabitants
    std::uint32_t ai_colony_below_land = 600;    ///< ... or becomes a colony with less free land than this (tiles)
    std::uint32_t ai_settlers_inhabitants = 22;  ///< the pioneers move on to the settlers
    std::uint32_t ai_grown_houses = 24;          ///< the settlers have grown with this many houses ...
    std::uint32_t ai_grown_settlers = 95;        ///< ... and this many settlers and above
    std::uint32_t ai_grown_seconds = 3000;       ///< ... or after this long in the stage
    std::uint32_t ai_grown_money = 8001;         ///< grown, they go on with this much gold (or good incomes)
    std::uint32_t ai_main2_settlers = 170;       ///< the main city goes on with this many settlers and above ...
    std::uint32_t ai_main2_money = 8001;         ///< ... and this much gold
    std::uint32_t ai_main2_rich_money = 15'001;  ///< ... or this much gold alone
    std::uint32_t ai_citizens_money = 8001;      ///< on to the citizens with this much gold
    std::uint32_t ai_citizens2_citizens = 250;   ///< the citizens' second stage: citizens and above ...
    std::uint32_t ai_citizens2_money = 6001;     ///< ... and gold
    std::uint32_t ai_citizens2_rich_money = 20'001;  ///< ... or gold alone
    std::uint32_t ai_merchants_citizens = 340;       ///< on to the merchants: citizens and above ...
    std::uint32_t ai_merchants_money = 6001;         ///< ... and gold
    std::uint32_t ai_merchants_rich_money = 25'001;  ///< ... or gold alone
    std::uint32_t ai_merchants_land = 951;           ///< with less free land the city stays small
    std::uint32_t ai_merchants2_merchants = 400;     ///< the merchants' second stage: merchants and above
    std::uint32_t ai_aristocrats_merchants = 500;    ///< on to the aristocrats: merchants and above ...
    std::uint32_t ai_aristocrats_money = 15'001;     ///< ... and gold
    std::uint32_t ai_aristocrats_land = 1101;        ///< with less free land the city stays small
    std::uint32_t ai_aristocrats2_money = 8001;  ///< the aristocrats' second stage, with their luxury goods in stock
    /// The rest of the stages' numbers ([computer_stages], version kBalanceWithMoreStages).
    std::uint32_t ai_colony_buildings = 7;             ///< a city founded with more buildings becomes a colony ...
    std::uint32_t ai_colony_other_people = 4;          ///< ... or with more than one other city of so many people
    std::uint32_t ai_colony_large_city = 1200;         ///< ... or another city of so many people
    std::uint32_t ai_founded_abandon_seconds = 480;    ///< a city founded is given up after so long
    std::uint32_t ai_pioneers_abandon_seconds = 1200;  ///< the pioneers' city the same
    std::uint32_t ai_colony_animal_tiles = 120;        ///< a colony without crops: a farm of animals per so many tiles
    std::uint32_t ai_colony_animals = 6;               ///< ... at most so many
    std::uint32_t ai_colony_luxury_tiles = 120;        ///< a colony with crops: a field per so many tiles
    std::uint32_t ai_grown_income = 11;                ///< grown, also with every city earning so much a minute
    std::uint32_t ai_settlers_luxury_settlers = 135;   ///< settlers that wait build workshops and luxury from so many
    std::uint32_t ai_settlers_luxury_fields = 4;       ///< ... so many fields of luxury crops
    std::uint32_t ai_main_idle_money = 4000;           ///< the main city grows on with so much gold
    std::uint32_t ai_citizens_luxury = 1;      ///< on to the citizens with more luxury goods in stock than this ...
    std::uint32_t ai_citizens_kontor = 2;      ///< ... or a Kontor above this level
    std::uint32_t ai_merchants2_kontor = 4;    ///< the merchants' second stage also with a Kontor of this level
    std::uint32_t ai_aristocrats2_luxury = 3;  ///< the aristocrats' second stage with more luxury goods than this
    /// The improved computers' armies and castles ([computer_military], version kBalanceWithMilitary);
    /// the original's computers (Rules::bugs.classic_ai) know none of them.
    std::uint32_t ai_castle_inhabitants = 350;   ///< the home city builds a castle from so many inhabitants ...
    std::uint32_t ai_castle_reserve = 2000;      ///< ... if so much gold is left after its cost
    std::uint32_t ai_inhabitants_per_unit = 40;  ///< an army of a swordsman's strength per so many inhabitants
    std::uint32_t ai_rival_army_percent = 75;    ///< ... at least so many percent of the strongest computer rival's
    /// The improved computers' gold before a city moves on ([computer_stages], version
    /// kBalanceWithRivalEconomy): so many percent of the gold the stages above ask of the original's.
    std::uint32_t ai_rival_money_percent = 25;
    /// The improved computers' strategy planner ([computer_strategy], version kBalanceWithStrategy).
    std::uint32_t ai_strategy_seconds = 60;  ///< a computer looks at its strategy this often on the easiest level ...
    std::uint32_t ai_strategy_level_seconds = 10;   ///< ... so much more often per level
    std::uint32_t ai_military_army_percent = 150;   ///< the army target while the goal is military
    std::uint32_t ai_conqueror_army_percent = 125;  ///< ... and for a conqueror always
    std::uint32_t ai_trader_army_percent = 80;      ///< ... and for a trader (never below the inhabitants' army)
    std::uint32_t ai_land_colony_money = 2000;      ///< gold in hand for a colony while the goal is land or gold
    std::uint32_t ai_pressure_percent = 150;        ///< a rival is pressed by a computer this many times as strong
    std::uint32_t ai_human_threat_percent = 15;  ///< humans count as stronger by this much per level above the second
    std::uint32_t ai_war_units = 6;              ///< a war is declared with an army of so many soldiers ...
    std::uint32_t ai_war_money = 1500;           ///< ... and so much gold in hand
    /// The trust a computer wants of an ally ([computer_strategy], version kBalanceWithTrust): minutes
    /// at peace with trade, up to 100.
    std::uint32_t ai_alliance_trust = 20;        ///< on the easiest level ...
    std::uint32_t ai_alliance_trust_level = 10;  ///< ... and so much more per level
    /// The improved computers' budget ([computer_budget], version kBalanceWithBudget): a plan that
    /// costs gold is made only while the gold, less what is set aside, stays above the cushion now
    /// and over the horizon.
    std::uint32_t ai_budget_horizon_minutes = 30;  ///< how far ahead a computer reckons its gold
    std::uint32_t ai_budget_cushion_minutes = 5;   ///< minutes of its costs, upkeep and goods bought it keeps
    /// Open1602: how far a human player sees when the map is not all visible (Rules::map_visibility,
    /// sim::Vision), in tiles; their land is seen as a whole ([vision], version kBalanceWithVision).
    std::uint32_t vision_ship = 10;           ///< around a large merchant ship, and a ship of no shipyard
    std::uint32_t vision_small_merchant = 9;  ///< around a small merchant ship (version kBalanceWithShipVision)
    std::uint32_t vision_small_warship = 11;  ///< around a small warship
    std::uint32_t vision_large_warship = 12;  ///< around a large warship
    std::uint32_t vision_unit = 6;            ///< around a soldier or other unit
    std::uint32_t vision_tower = 12;          ///< around a cannon tower
    std::uint32_t vision_castle = 14;         ///< around a castle
    /// Changed values of buildings, sorted by id and field, each at most once.
    std::vector<BuildingValue> buildings;
    /// Changed values of figures, sorted by number and field, each at most once.
    std::vector<FigureValue> figures;
    /// The computers' build orders a package changed (computers.toml), sorted by list, each once.
    std::vector<ComputerOrder> computer_orders;
    /// The computers' producers a package changed ([producer.<name>] of computers.toml), sorted by
    /// slot, each once.
    std::vector<ComputerProducer> computer_producers;
    /// The slots of the computers' city records as the packages changed them (slots.toml): every
    /// slot of the original's by number, empty for the original's (computer_slots_of).
    std::vector<ComputerSlot> computer_slots;
    /// The packages' climates (climates.toml), in load order; WorldIsland::climate numbers them from 1.
    std::vector<Climate> climates;

    friend bool operator==(const Balance&, const Balance&) = default;
};

/// One value of Balance as balance.toml names it ([table] key) and its limits.
struct BalanceField {
    std::string_view table;
    std::string_view key;
    std::uint32_t Balance::*value;
    std::uint32_t min;
    std::uint32_t max;
    std::uint16_t version = 1;  ///< the version of the section BALA that holds it first
};

/// The version of the section BALA with the computers' values.
inline constexpr std::uint16_t kBalanceWithComputers = 2;
/// The version of the section BALA with the computers' stages.
inline constexpr std::uint16_t kBalanceWithStages = 3;
/// The version of the section BALA with the rest of the computers' stages.
inline constexpr std::uint16_t kBalanceWithMoreStages = 4;
/// The version of the section BALA with the computers' armies and castles.
inline constexpr std::uint16_t kBalanceWithMilitary = 5;
/// The version of the section BALA with the improved computers' share of the stages' gold.
inline constexpr std::uint16_t kBalanceWithRivalEconomy = 6;
/// The version of the section BALA with the improved computers' strategy planner.
inline constexpr std::uint16_t kBalanceWithStrategy = 7;
/// The version of the section BALA with the improved computers' war plans.
inline constexpr std::uint16_t kBalanceWithWar = 8;
/// The version of the section BALA with the improved computers' budget.
inline constexpr std::uint16_t kBalanceWithBudget = 9;
/// The version of the section BALA with the sight ranges of the map visibility.
inline constexpr std::uint16_t kBalanceWithVision = 10;
/// The version of the section BALA with a sight range for each ship type.
inline constexpr std::uint16_t kBalanceWithShipVision = 11;
/// The version of the section BALA with the trust a computer wants of an ally.
inline constexpr std::uint16_t kBalanceWithTrust = 12;

/// Every value, in the order of the section BALA.
inline constexpr std::array<BalanceField, 91> kBalanceFields = {{
    {"trader", "max_held", &Balance::trader_max_held, 1, 200},
    {"trader", "max_buy", &Balance::trader_max_buy, 1, 200},
    {"trader", "restock_seconds", &Balance::trader_restock_s, 1, 3600},
    {"castle", "interval_seconds", &Balance::castle_interval_s, 1, 600},
    {"castle", "unload_range", &Balance::castle_unload_range, 1, 16},
    {"disasters", "fire_spread", &Balance::fire_spread, 0, 128},
    {"disasters", "plague_radius", &Balance::plague_radius, 0, 16},
    {"computers", "steady_below", &Balance::ai_steady_below, 0, 1'000'000, kBalanceWithComputers},
    {"computers", "steady_money", &Balance::ai_steady_money, 0, 100'000, kBalanceWithComputers},
    {"computers", "founding_below", &Balance::ai_founding_below, 0, 1'000'000, kBalanceWithComputers},
    {"computers", "founding_money", &Balance::ai_founding_money, 0, 100'000, kBalanceWithComputers},
    {"computers", "founding_bricks", &Balance::ai_founding_bricks, 0, 100, kBalanceWithComputers},
    {"computers", "subsidy_poor_below", &Balance::ai_subsidy_poor_below, 0, 1'000'000, kBalanceWithComputers},
    {"computers", "subsidy_poor_money", &Balance::ai_subsidy_poor_money, 0, 100'000, kBalanceWithComputers},
    {"computers", "subsidy_below", &Balance::ai_subsidy_below, 0, 1'000'000, kBalanceWithComputers},
    {"computers", "subsidy_money", &Balance::ai_subsidy_money, 0, 100'000, kBalanceWithComputers},
    {"computers", "subsidy_wood", &Balance::ai_subsidy_wood, 0, 100, kBalanceWithComputers},
    {"computers", "subsidy_tools", &Balance::ai_subsidy_tools, 0, 100, kBalanceWithComputers},
    {"computers", "colony_wood_below", &Balance::ai_colony_wood_below, 0, 100, kBalanceWithComputers},
    {"computers", "colony_wood", &Balance::ai_colony_wood, 0, 100, kBalanceWithComputers},
    {"computers", "colony_tools_below", &Balance::ai_colony_tools_below, 0, 100, kBalanceWithComputers},
    {"computers", "colony_tools", &Balance::ai_colony_tools, 0, 100, kBalanceWithComputers},
    {"computers", "colony_food_below", &Balance::ai_colony_food_below, 0, 100, kBalanceWithComputers},
    {"computers", "colony_food", &Balance::ai_colony_food, 0, 100, kBalanceWithComputers},
    {"computers", "colony_bricks_below", &Balance::ai_colony_bricks_below, 0, 100, kBalanceWithComputers},
    {"computers", "colony_bricks", &Balance::ai_colony_bricks, 0, 100, kBalanceWithComputers},
    {"computer_stages", "pioneers_inhabitants", &Balance::ai_pioneers_inhabitants, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "colony_below_land", &Balance::ai_colony_below_land, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "settlers_inhabitants", &Balance::ai_settlers_inhabitants, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "grown_houses", &Balance::ai_grown_houses, 0, 100'000, kBalanceWithStages},
    {"computer_stages", "grown_settlers", &Balance::ai_grown_settlers, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "grown_seconds", &Balance::ai_grown_seconds, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "grown_money", &Balance::ai_grown_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "main2_settlers", &Balance::ai_main2_settlers, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "main2_money", &Balance::ai_main2_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "main2_rich_money", &Balance::ai_main2_rich_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "citizens_money", &Balance::ai_citizens_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "citizens2_citizens", &Balance::ai_citizens2_citizens, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "citizens2_money", &Balance::ai_citizens2_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "citizens2_rich_money", &Balance::ai_citizens2_rich_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "merchants_citizens", &Balance::ai_merchants_citizens, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "merchants_money", &Balance::ai_merchants_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "merchants_rich_money", &Balance::ai_merchants_rich_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "merchants_land", &Balance::ai_merchants_land, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "merchants2_merchants", &Balance::ai_merchants2_merchants, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "aristocrats_merchants", &Balance::ai_aristocrats_merchants, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "aristocrats_money", &Balance::ai_aristocrats_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "aristocrats_land", &Balance::ai_aristocrats_land, 0, 1'000'000, kBalanceWithStages},
    {"computer_stages", "aristocrats2_money", &Balance::ai_aristocrats2_money, 0, 10'000'000, kBalanceWithStages},
    {"computer_stages", "colony_buildings", &Balance::ai_colony_buildings, 0, 100'000, kBalanceWithMoreStages},
    {"computer_stages", "colony_other_people", &Balance::ai_colony_other_people, 0, 1'000'000, kBalanceWithMoreStages},
    {"computer_stages", "colony_large_city", &Balance::ai_colony_large_city, 0, 1'000'000, kBalanceWithMoreStages},
    {"computer_stages", "founded_abandon_seconds", &Balance::ai_founded_abandon_seconds, 1, 1'000'000,
     kBalanceWithMoreStages},
    {"computer_stages", "pioneers_abandon_seconds", &Balance::ai_pioneers_abandon_seconds, 1, 1'000'000,
     kBalanceWithMoreStages},
    {"computer_stages", "colony_animal_tiles", &Balance::ai_colony_animal_tiles, 1, 1'000'000, kBalanceWithMoreStages},
    {"computer_stages", "colony_animals", &Balance::ai_colony_animals, 0, 1000, kBalanceWithMoreStages},
    {"computer_stages", "colony_luxury_tiles", &Balance::ai_colony_luxury_tiles, 1, 1'000'000, kBalanceWithMoreStages},
    {"computer_stages", "grown_income", &Balance::ai_grown_income, 0, 100'000, kBalanceWithMoreStages},
    {"computer_stages", "settlers_luxury_settlers", &Balance::ai_settlers_luxury_settlers, 0, 1'000'000,
     kBalanceWithMoreStages},
    {"computer_stages", "settlers_luxury_fields", &Balance::ai_settlers_luxury_fields, 0, 1000, kBalanceWithMoreStages},
    {"computer_stages", "main_idle_money", &Balance::ai_main_idle_money, 0, 10'000'000, kBalanceWithMoreStages},
    {"computer_stages", "citizens_luxury", &Balance::ai_citizens_luxury, 0, 100, kBalanceWithMoreStages},
    {"computer_stages", "citizens_kontor", &Balance::ai_citizens_kontor, 0, 4, kBalanceWithMoreStages},
    {"computer_stages", "merchants2_kontor", &Balance::ai_merchants2_kontor, 1, 5, kBalanceWithMoreStages},
    {"computer_stages", "aristocrats2_luxury", &Balance::ai_aristocrats2_luxury, 0, 100, kBalanceWithMoreStages},
    {"computer_military", "castle_inhabitants", &Balance::ai_castle_inhabitants, 0, 1'000'000, kBalanceWithMilitary},
    {"computer_military", "castle_reserve", &Balance::ai_castle_reserve, 0, 10'000'000, kBalanceWithMilitary},
    {"computer_military", "inhabitants_per_unit", &Balance::ai_inhabitants_per_unit, 0, 1'000'000,
     kBalanceWithMilitary},
    {"computer_military", "rival_army_percent", &Balance::ai_rival_army_percent, 0, 1000, kBalanceWithMilitary},
    {"computer_stages", "rival_money_percent", &Balance::ai_rival_money_percent, 0, 1000, kBalanceWithRivalEconomy},
    {"computer_strategy", "strategy_seconds", &Balance::ai_strategy_seconds, 1, 3600, kBalanceWithStrategy},
    {"computer_strategy", "strategy_level_seconds", &Balance::ai_strategy_level_seconds, 0, 3600, kBalanceWithStrategy},
    {"computer_strategy", "military_army_percent", &Balance::ai_military_army_percent, 0, 1000, kBalanceWithStrategy},
    {"computer_strategy", "conqueror_army_percent", &Balance::ai_conqueror_army_percent, 0, 1000, kBalanceWithStrategy},
    {"computer_strategy", "trader_army_percent", &Balance::ai_trader_army_percent, 0, 1000, kBalanceWithStrategy},
    {"computer_strategy", "land_colony_money", &Balance::ai_land_colony_money, 0, 10'000'000, kBalanceWithStrategy},
    {"computer_strategy", "pressure_percent", &Balance::ai_pressure_percent, 100, 1000, kBalanceWithStrategy},
    {"computer_strategy", "human_threat_percent", &Balance::ai_human_threat_percent, 0, 1000, kBalanceWithStrategy},
    {"computer_strategy", "war_units", &Balance::ai_war_units, 0, 1000, kBalanceWithWar},
    {"computer_strategy", "war_money", &Balance::ai_war_money, 0, 10'000'000, kBalanceWithWar},
    {"computer_budget", "horizon_minutes", &Balance::ai_budget_horizon_minutes, 1, 1440, kBalanceWithBudget},
    {"computer_budget", "cushion_minutes", &Balance::ai_budget_cushion_minutes, 0, 1440, kBalanceWithBudget},
    {"vision", "ship", &Balance::vision_ship, 0, 64, kBalanceWithVision},
    {"vision", "unit", &Balance::vision_unit, 0, 64, kBalanceWithVision},
    {"vision", "tower", &Balance::vision_tower, 0, 64, kBalanceWithVision},
    {"vision", "castle", &Balance::vision_castle, 0, 64, kBalanceWithVision},
    {"vision", "small_merchant", &Balance::vision_small_merchant, 0, 64, kBalanceWithShipVision},
    {"vision", "small_warship", &Balance::vision_small_warship, 0, 64, kBalanceWithShipVision},
    {"vision", "large_warship", &Balance::vision_large_warship, 0, 64, kBalanceWithShipVision},
    {"computer_strategy", "alliance_trust", &Balance::ai_alliance_trust, 0, 100, kBalanceWithTrust},
    {"computer_strategy", "alliance_trust_level", &Balance::ai_alliance_trust_level, 0, 100, kBalanceWithTrust},
}};

/// The version of the section BALA that `balance` needs: the first that holds every value that is
/// not the original's, 1 while the computers' values are, so that an older Open1602 still reads it.
[[nodiscard]] std::uint16_t balance_version(const Balance& balance) noexcept;

/// A field of a building as balance.toml names it and its limits there.
struct BuildingFieldInfo {
    std::string_view key;
    BuildingField field;
    std::uint32_t min;
    std::uint32_t max;
};

/// Every field of a building, in the order of BuildingField.
inline constexpr std::array<BuildingFieldInfo, 16> kBuildingFields = {{
    {"produce", BuildingField::Produce, 1, 64},
    {"raw", BuildingField::Raw, 1, 64},
    {"raw2", BuildingField::Raw2, 1, 64},
    {"interval", BuildingField::Interval, 1, 3600},
    {"max_stock", BuildingField::MaxStock, 1, 255},
    {"running_cost", BuildingField::RunningCost, 0, 1000},
    {"idle_cost", BuildingField::IdleCost, 0, 1000},
    {"cost_money", BuildingField::BuildMoney, 0, 100000},
    {"cost_tools", BuildingField::BuildTools, 0, 255},
    {"cost_wood", BuildingField::BuildWood, 0, 255},
    {"cost_bricks", BuildingField::BuildBricks, 0, 255},
    {"cost_cannons", BuildingField::BuildCannons, 0, 255},
    {"radius", BuildingField::Radius, 1, 32},
    {"workers", BuildingField::Workers, 0, 1000},
    {"max_idle", BuildingField::MaxIdle, 1, 1000},
    {"health", BuildingField::Health, 0, 10000},
}};

/// A field of a figure as figures.toml names it and its limits there.
struct FigureFieldInfo {
    std::string_view key;
    FigureField field;
    std::uint32_t min;
    std::uint32_t max;
};

/// Every field of a figure, in the order of FigureField.
inline constexpr std::array<FigureFieldInfo, 13> kFigureFields = {{
    {"speed", FigureField::Speed, 1, 10000},
    {"max_carry", FigureField::MaxCarry, 1, 64},
    {"work_time", FigureField::WorkTime, 1, 600000},
    {"health", FigureField::Health, 1, 10000},
    {"hit", FigureField::Hit, 0, 1000},
    {"range", FigureField::Range, 1, 32},
    {"shot_time", FigureField::ShotTime, 1, 60000},
    {"cannons", FigureField::Cannons, 0, 100},
    {"price", FigureField::Price, 0, 100000},
    {"material", FigureField::Material, 0, 255},
    {"holds", FigureField::Holds, 1, 8},  // at most the wares of a route stop (RouteStop::kEntries)
    {"load_slowdown", FigureField::LoadSlowdown, 0, 100},
    {"units_per_hold", FigureField::UnitsPerHold, 1, 2},  // CargoSlot keeps two
}};

/// Whether every value lies within its limits and the building and figure values are sorted and
/// each given once (a savegame's are checked with it).
[[nodiscard]] bool valid(const Balance& balance) noexcept;

/// Whether the values of kBalanceFields are the original's (the building values not counted).
[[nodiscard]] bool original_numbers(const Balance& balance) noexcept;

/// Sets one value of a building, replacing the one given before.
void set_building_value(Balance& balance, BuildingValue value);

/// Adds the values of `under` that `balance` does not set itself (a rule's values under the mods').
void add_building_values(Balance& balance, const std::vector<BuildingValue>& under);
/// Sets one value of a figure, replacing the one given before.
void set_figure_value(Balance& balance, FigureValue value);

/// The file of a content package with its changes to the balance.
inline constexpr std::string_view kBalanceFile = "balance.toml";

/// Changes `balance` value by value as the balance.toml of `package` (UTF-8) says. Problems go to
/// `warnings` with the file and the line; a value out of its limits or of a wrong type is passed
/// over, a file that is no valid data file as a whole.
void apply_balance_file(Balance& balance, std::string_view package, std::string_view utf8,
                        std::vector<std::string>& warnings);

/// The files of a content package with changed values of the original's buildings and figures
/// (docs/modding/values.md). balance.toml takes the buildings' tables too.
inline constexpr std::string_view kBuildingsFile = "buildings.toml";
inline constexpr std::string_view kFiguresFile = "figures.toml";
/// Changes values of buildings as the buildings.toml of `package` says, as apply_balance_file. A
/// table may also name a building a package added (`own`, docs/modding/own-buildings.md).
void apply_buildings_file(Balance& balance, std::string_view package, std::string_view utf8,
                          std::vector<std::string>& warnings, std::span<const assets::OwnBuilding> own = {});
/// Changes values of figures as the figures.toml of `package` says, as apply_balance_file. A
/// table may also name a figure a package added (`own`, docs/modding/own-figures.md).
void apply_figures_file(Balance& balance, std::string_view package, std::string_view utf8,
                        std::vector<std::string>& warnings, std::span<const assets::OwnFigure> own = {});
/// Drops the values of buildings `buildings` does not have, with a warning each.
void drop_unknown_buildings(Balance& balance, const assets::BuildingTable& buildings,
                            std::vector<std::string>& warnings);

/// Makes `table` the building table of a game with `balance`: every value a package may change is
/// first taken back from `original` (the same table as loaded), then the game's values are set.
/// The types keep their places, so pointers into the table stay valid.
void apply_building_values(assets::BuildingTable& table, const assets::BuildingTable& original, const Balance& balance);
/// Gives `table` the classes of inhabitants of a game (World::resident_classes()): `classes`, or
/// those of `original` when the game has none of its own (docs/modding/classes.md).
void apply_resident_classes(assets::BuildingTable& table, const assets::BuildingTable& original,
                            std::span<const assets::ResidentClass> classes);
/// Gives `table` the unlock levels of a game (World::infra_levels()): `levels`, or those of
/// `original` when the game has none of its own (docs/modding/levels.md).
void apply_infra_levels(assets::BuildingTable& table, const assets::BuildingTable& original,
                        std::span<const assets::InfraLevel> levels);
/// Drops the values of figures `figures` does not have, with a warning each.
void drop_unknown_figures(Balance& balance, const assets::FigureTable& figures, std::vector<std::string>& warnings);
/// Makes `table` the figure table of a game with `balance`, as apply_building_values.
void apply_figure_values(assets::FigureTable& table, const assets::FigureTable& original, const Balance& balance);

/// The building values a rule brings (Rules::revised_bread: data/balance/revised_bread.toml,
/// compiled in), to go under those of the packages.
[[nodiscard]] std::vector<BuildingValue> rule_building_values(const Rules& rules);
/// The figure values a rule brings (Rules::large_ship_holds: data/balance/large_ship_holds.toml,
/// compiled in), to go under those of the packages.
[[nodiscard]] std::vector<FigureValue> rule_figure_values(const Rules& rules);

/// Adds the values of `under` that `balance` does not set itself (a rule's values under the mods').
void add_figure_values(Balance& balance, const std::vector<FigureValue>& under);

/// Takes out the values of `over` that `balance` still holds unchanged (same building, field and
/// value): the values an earlier game's rules brought, when a saved world starts anew with others.
void remove_building_values(Balance& balance, const std::vector<BuildingValue>& over);
/// As remove_building_values, for the values of figures.
void remove_figure_values(Balance& balance, const std::vector<FigureValue>& over);

}  // namespace o1602::sim
