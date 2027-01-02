// SPDX-License-Identifier: GPL-3.0-or-later
//
// State of the computer players. The original rebuilds it from the world after every load;
// Open1602 saves it with the game and rebuilds it only for games of the original.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "o1602/assets/game_data.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/sim/player.hpp"

namespace o1602::sim::ai {

/// Version of the saved state of the computer players. 2 dropped what nothing read (GB-5): the
/// attack plans and the islands' state byte. 3 added the deferred yard request (GB-2). 4 added the
/// target of a search (Search::target_x/target_y, task kClaimLand). 5 added the slots of the
/// packages' producers (kSlots and up, ai_chains.hpp). Every version from kFirstStateVersion on loads.
/// The newest is kStateVersion, below the versions' list.
inline constexpr std::uint32_t kStateWithPackageSlots = 5;
/// Version 6: a city record's flags and a search's service as 64 bits, for the public buildings of a
/// kind of their own above the second. The computers write it only when one of those needs it.
inline constexpr std::uint32_t kStateWithWideFlags = 6;
/// Version 7: the farm a city is to move and the one a search moves (CityPlan::move_x/move_y,
/// Search::move_x/move_y). Written only while a move is due.
inline constexpr std::uint32_t kStateWithMove = 7;
/// Version 8: the number a computer's town plans are drawn from (AiPlayer::town_seed).
inline constexpr std::uint32_t kStateWithTownSeed = 8;
/// Version 9: when an improved computer's fleet target last held and the islands it gave a city up on
/// (AiPlayer::fleet_ms, AiPlayer::left_islands). Written only once one of them is set.
inline constexpr std::uint32_t kStateWithLeftIslands = 9;
/// Version 10: an improved computer's strategy: its character, its goal and its stance towards each
/// player (AiPlayer::strategy). Written only once a character is drawn.
inline constexpr std::uint32_t kStateWithStrategy = 10;
/// Version 11: an improved computer's war plan (Strategy::war_target and the rest). Written only
/// while or after a computer planned a war.
inline constexpr std::uint32_t kStateWithWarPlan = 11;
/// Version 12: when an improved computer called its colony ship home to load and with what
/// (Settlement::load_ms, load_food).
/// Written only while a ship is being loaded.
inline constexpr std::uint32_t kStateWithColonyLoad = 12;
/// Version 13: whether an improved computer arms for a war (Strategy::war_arming), which sets its
/// army budget until its next look. Written only while a computer arms.
inline constexpr std::uint32_t kStateWithArming = 13;
/// Version 14: an improved computer's colony plan (Settlement::plan_crop, plan_ms, plan_ship).
/// Written only while it has one.
inline constexpr std::uint32_t kStateWithColonyPlan = 14;
/// Version 15: what the improved computers saw of foreign warships in a fight (State::sightings).
/// Written only once one was seen.
inline constexpr std::uint32_t kStateWithSightings = 15;
/// Version 16: the islands an improved computer's war freed (Strategy::freed_islands). Written only
/// once one was freed.
inline constexpr std::uint32_t kStateWithFreedIslands = 16;
/// Version 17: the soldiers an improved computer's war lacks for the next city it attacks
/// (Strategy::war_party, war_party_city). Written only while it lacks some.
inline constexpr std::uint32_t kStateWithWarParty = 17;
/// Version 18: the attacks an improved computer started on a city without landing there since
/// (Strategy::attack_tries). Written only while it has some.
inline constexpr std::uint32_t kStateWithAttackTries = 18;
/// Version 19: the asks for help an improved computer got from its allies (Strategy::help_asks).
/// Written only while it has some.
inline constexpr std::uint32_t kStateWithHelpAsks = 19;
/// Version 20: when an improved computer last withdrew an alliance offer, by partner
/// (Strategy::offers_withdrawn). Written only while it has some.
inline constexpr std::uint32_t kStateWithWithdrawnOffers = 20;
/// Version 21: the aggressor (character::kAggressor), which the versions before do not know: written
/// only while a computer has it, so that an older Open1602 skips the computers' state (the part is
/// optional) and its computers look at the world anew instead of refusing the game.
inline constexpr std::uint32_t kStateWithAggressor = kStateWithWithdrawnOffers + 1;
/// Version 22: whom an aggressor was appeased by while its peace offers wait (Strategy::appeased),
/// written only while one waits.
inline constexpr std::uint32_t kStateWithAppeasement = kStateWithAggressor + 1;
inline constexpr std::uint32_t kStateWithRaid =
    kStateWithAppeasement + 1;  ///< version 23, staged attacks and short raids
inline constexpr std::uint32_t kStateWithRaidDeadline = kStateWithRaid + 1;
/// Version 25: a city's guard post cursor of 32 bits (CityPlan::post_cursor), as an improved
/// computer keeps a post for each of its markets; written only while a cursor is past 255.
inline constexpr std::uint32_t kStateWithWidePostCursor = kStateWithRaidDeadline + 1;
/// Version 26: the asks for help a computer made to its allies (Strategy::asks_made), written only
/// while one waits.
inline constexpr std::uint32_t kStateWithAsksMade = kStateWithWidePostCursor + 1;
/// Version 27: whether a city walled in by mountains waits for the means to cross them
/// (CityPlan::crossing), written only while one waits.
inline constexpr std::uint32_t kStateWithCrossing = kStateWithAsksMade + 1;
/// Version 28: a ship on fleet defense (kMissionDefend).
inline constexpr std::uint32_t kStateWithFleetDefense = kStateWithCrossing + 1;
/// Version 29: the industrialist (character::kIndustrialist), as version 21 the aggressor: written
/// only while a computer has it; an older version that holds it loads nothing.
inline constexpr std::uint32_t kStateWithIndustrialist = kStateWithFleetDefense + 1;
/// Version 30: the industrialist's timber outpost (stage::kTimber) or the trip that founds it; written
/// only while there is one, so that an older Open1602 skips the computers' state (the part is
/// optional) instead of holding a city at a stage it does not know.
inline constexpr std::uint32_t kStateWithTimber = kStateWithIndustrialist + 1;
/// Version 31: the attackers an industrialist has yet to settle with (Strategy::grievances); written
/// only while it has some.
inline constexpr std::uint32_t kStateWithGrievances = kStateWithTimber + 1;
/// Version 32: the towns an improved computer refreshed in the round under way (CityPlan::refreshed);
/// written only while a round is under way.
inline constexpr std::uint32_t kStateWithRefreshRound = kStateWithGrievances + 1;
/// Version 33: the plots of an industrialist's town plan (CityPlan::plots); written only while a town
/// has one. An older state has none, and its towns plan anew on the ground they find.
inline constexpr std::uint32_t kStateWithPlots = kStateWithRefreshRound + 1;
inline constexpr std::uint32_t kStateVersion = kStateWithPlots;
/// A help ask's key: the ally times this plus the enemy, one byte each (PlayerId).
inline constexpr std::uint32_t kHelpKey = 256;
inline constexpr std::uint32_t kFirstStateVersion = 1;

/// Task ids of the computer players, numbered as in the original.
enum Task : std::uint8_t {
    kRoot = 0x00,  ///< empty stack: city round robin, colonisation, giving up
    kSettleArea = 0x02,
    kSettleSite = 0x03,
    kSettleLand = 0x04,
    kDevelop = 0x05,
    kRoads = 0x06,
    kLayout = 0x07,
    kSurvey = 0x08,
    kWoodcutter = 0x09,
    kHunter = 0x0A,
    kBakery = 0x0B,
    kMill = 0x0C,
    kGrainFarm = 0x0D,
    kHouses = 0x0E,
    kKapelle = 0x0F,
    kQuarry = 0x10,
    kStonemason = 0x11,
    kCotton = 0x12,
    kWeaving = 0x13,
    kWine = 0x14,
    kWirt = 0x15,
    kMarket = 0x16,
    kSpices = 0x17,
    kSchule = 0x18,
    kCocoa = 0x19,
    kCattle = 0x1A,
    kButcher = 0x1B,
    kTobacco = 0x1C,
    kTobaccoGoods = 0x1D,
    kIronMine = 0x1E,
    kSmelter = 0x1F,
    kToolsmith = 0x20,
    kShipyard = 0x21,
    kKontorUpgrade = 0x22,
    kPaving = 0x23,
    kTailor = 0x24,
    kSheep = 0x25,
    kSugar = 0x26,
    kRum = 0x27,
    kFisher = 0x28,
    kKlinik = 0x29,
    kKirche = 0x2A,
    kBadehaus = 0x2B,
    kTowers = 0x2C,
    kAbandon = 0x2E,
    kSwords = 0x2F,
    kMuskets = 0x30,
    kCannonFoundry = 0x31,
    kCastle = 0x32,
    kPirateHouses = 0x33,
    kGoldMine = 0x34,
    kHochschule = 0x35,
    kTheater = 0x36,
    kGoldsmith = 0x37,
    kGalgen = 0x38,
    kBrunnen = 0x3A,
    kShipyardUpgrade = 0x3B,
    kDenkmal = 0x3C,
    /// Open1602: a market that brings a deposit the city wants into its land (Engine::claim_land).
    kClaimLand = 0x3D,
    /// Open1602: the public buildings of a kind of their own (slots.toml `kind = "public"`), the
    /// j-th kOwnPublicFirst + j (computer_slots.hpp, own_public_slot), up to kOwnPublicLast.
    kOwnPublicFirst = 0x3E,
    kOwnPublicLast = 0x3E + assets::kMaxOwnServices - 1,
    /// Open1602 (Rules::more_kontors): a further Kontor where the city's ships sail far to the first.
    kKontorMore = kOwnPublicLast + 1,
    /// Open1602: a storehouse of a package, a new one or the next step of one that stands.
    kStorehouse = kKontorMore + 1,
};

/// Building slots of a city record: what the city has of each kind of building.
enum Slot : std::uint8_t {
    kSlotKontor = 0x00,  ///< the Kontor's level 1..4, not a count
    kSlotWoodcutter = 0x01,
    kSlotHunter = 0x02,
    kSlotGrain = 0x03,
    kSlotMill = 0x04,
    kSlotBakery = 0x05,
    kSlotQuarry = 0x06,
    kSlotStonemason = 0x07,
    kSlotMarket = 0x08,
    kSlotHouses = 0x09,
    kSlotKapelle = 0x0A,
    kSlotCotton = 0x0B,
    kSlotWebstube = 0x0C,
    kSlotWine = 0x0D,
    kSlotWirt = 0x0E,
    kSlotSpices = 0x0F,
    kSlotSchule = 0x10,
    kSlotCocoa = 0x11,
    kSlotCattle = 0x12,
    kSlotButcher = 0x13,
    kSlotTobacco = 0x14,
    kSlotTobaccoGoods = 0x15,
    kSlotIronMine = 0x16,
    kSlotSmelter = 0x17,
    kSlotToolsmith = 0x18,
    kSlotShipyard = 0x19,  ///< 1 small yard, 2 big yard
    kSlotStoneRoads = 0x1A,
    kSlotTailor = 0x1B,
    kSlotSheep = 0x1C,
    kSlotSugar = 0x1D,
    kSlotRum = 0x1E,
    kSlotFisher = 0x1F,
    kSlotFood = 0x20,     ///< every food producer
    kSlotAlcohol = 0x21,  ///< every alcohol producer
    kSlotKlinik = 0x22,
    kSlotWeberei = 0x23,
    kSlotRumBuilt = 0x24,  ///< the original's second rum counter (S-098); Open1602 counts slot 0x1E
    kSlotKirche = 0x25,
    kSlotBadehaus = 0x26,
    kSlotWoodTower = 0x27,
    kSlotStoneTower = 0x28,
    kSlotPirateTower = 0x29,
    kSlotStorehouse = 0x2A,  ///< Open1602: the storehouses of packages (unused by the original)
    kSlotSwords = 0x2B,
    kSlotMuskets = 0x2C,
    kSlotCannons = 0x2D,
    kSlotCastle = 0x2E,
    kSlotPirateHouses = 0x2F,
    kSlotGoldMine = 0x30,
    kSlotHochschule = 0x31,
    kSlotTheater = 0x32,
    kSlotGalgen = 0x33,
    kSlotGoldsmith = 0x34,
    kSlotBrunnen = 0x35,
    kSlotDenkmal = 0x36,
};
inline constexpr std::size_t kSlots = 0x37;
/// Slots of a city record with those of the packages' producers (kSlots and up, ai_chains.hpp): one
/// for every value of a slot number, so no slot number reaches past the record.
inline constexpr std::size_t kAllSlots = 0x100;

/// Flags of a city record.
namespace city_flag {
inline constexpr std::uint64_t kAbandon = 0x0001;   ///< give the city up (task 0x2E)
inline constexpr std::uint64_t kSurveyed = 0x0002;  ///< task 8 ran this visit: the sweep may work
inline constexpr std::uint64_t kKlinik = 0x0004;    ///< "covered" bits of the public buildings
inline constexpr std::uint64_t kKapelle = 0x0008;
inline constexpr std::uint64_t kMarket = 0x0010;
inline constexpr std::uint64_t kWirt = 0x0020;
inline constexpr std::uint64_t kSchule = 0x0040;
inline constexpr std::uint64_t kKirche = 0x0080;
inline constexpr std::uint64_t kBadehaus = 0x0100;
inline constexpr std::uint64_t kHochschule = 0x0200;
inline constexpr std::uint64_t kTheater = 0x0400;
inline constexpr std::uint64_t kGalgen = 0x0800;
inline constexpr std::uint64_t kBrunnen = 0x1000;
/// Open1602: the "covered" bit of the j-th public building of a kind of its own (slots.toml
/// `kind = "public"`), bits 13 to 62.
[[nodiscard]] constexpr std::uint64_t own_public(std::size_t j) noexcept {
    return std::uint64_t{1} << (13 + j);
}
/// Open1602 (Rules::more_kontors): no site for a further Kontor was found; searched again when land
/// changes (land_freed) or at the hourly new start.
inline constexpr std::uint64_t kNoKontorSite = std::uint64_t{1} << 63;
static_assert(13 + assets::kMaxOwnServices <= 63);
}  // namespace city_flag

/// Development stages of a city (switch of task 5).
namespace stage {
inline constexpr std::uint8_t kFounded = 0x00;
inline constexpr std::uint8_t kColony = 0x01;  ///< a city that grows raw materials (terminal)
/// Open1602: the industrialist's timber outpost, foresters only (start_timber_trip), until its island
/// takes a crop the home city needs (colony_plan makes it kColony).
inline constexpr std::uint8_t kTimber = 0x02;
inline constexpr std::uint8_t kPioneers = 0x14;
inline constexpr std::uint8_t kSettlers = 0x15;
inline constexpr std::uint8_t kSecond = 0x16;  ///< a smaller city next to the main one
inline constexpr std::uint8_t kSecondLuxury = 0x17;
inline constexpr std::uint8_t kSecondFarming = 0x18;
inline constexpr std::uint8_t kMain = 0x1E;
inline constexpr std::uint8_t kMain2 = 0x1F;
inline constexpr std::uint8_t kCitizens = 0x20;
inline constexpr std::uint8_t kCitizens2 = 0x21;
inline constexpr std::uint8_t kCitizensSmall = 0x22;
inline constexpr std::uint8_t kMerchants = 0x28;
inline constexpr std::uint8_t kMerchants2 = 0x29;
inline constexpr std::uint8_t kMerchantsSmall = 0x2C;
inline constexpr std::uint8_t kAristocrats = 0x32;
inline constexpr std::uint8_t kAristocrats2 = 0x33;
}  // namespace stage

struct SlotState {
    std::uint16_t count = 0;
    /// Searches tried while below the order's NeedDef::attempts (a std::uint8_t). Improved
    /// computers' ore and gold mine slots (develop_mine) also use it past that: 255 after a failed
    /// search, or the id of the building (above 255) the city could not pay for, which
    /// rearm_mines() waits for. Saved as 16 bits, so the id survives a reload.
    std::uint16_t attempts = 0;
    std::uint16_t fail_level = 0;
    friend bool operator==(const SlotState&, const SlotState&) = default;
};

/// A market of the city that soldiers guard.
struct GuardPost {
    std::uint16_t x = 0;
    std::uint16_t y = 0;
};

/// Open1602: a plot of the Industrialist's town plan (Engine::service_areas()). It stays where it was
/// planned, whatever is built on it or pulled down.
struct ServicePlot {
    std::uint16_t x = 0;  ///< its first tile
    std::uint16_t y = 0;
    bool centre = false;  ///< for church, bath house and theatre; else a block for the small services
    bool turned = false;  ///< the longer side of a centre runs along y, that of a block along x
    friend bool operator==(const ServicePlot&, const ServicePlot&) = default;
};

/// What the computer knows and wants of one of its cities.
struct CityPlan {
    std::uint16_t island = 0;   ///< index into World::islands()
    std::uint8_t city = 0;      ///< city number on the island
    std::uint16_t sweep_x = 0;  ///< cursor of the maintenance sweep
    std::uint16_t sweep_y = 0;
    std::uint16_t tower_ring = 0;   ///< ring around the Kontor the towers search
    std::uint16_t paving_ring = 0;  ///< ring around the Kontor the paving searches
    std::uint8_t stage = 0;
    std::uint64_t stage_ms = 0;  ///< game time the stage began
    std::uint32_t land = 0;      ///< usable land of the city, tiles
    std::uint32_t land_percent = 0;
    std::uint64_t flags = 0;  ///< city_flag
    std::array<SlotState, kAllSlots> slots{};
    std::optional<std::pair<std::uint16_t, std::uint16_t>> doctor;  ///< tile of the Klinik
    std::vector<GuardPost> posts;                                   ///< the city's markets
    std::uint32_t post_cursor = 0;
    /// Open1602: the farm the sweep found without room for its fields, to move when the city plans
    /// its next building (relocate_farm), its tile; -1 none.
    std::int32_t move_x = -1;
    std::int32_t move_y = -1;
    bool refreshed = false;          ///< Open1602: had its refresh in the round under way (refresh_turn)
    std::vector<ServicePlot> plots;  ///< Open1602: the Industrialist's town plan, in the order planned
    /// Open1602: the city found land worth a crossing behind a mountain range but lacked the goods or
    /// gold for the next market (cross_range); it tries again at its surveys once it has them.
    bool crossing = false;
};

/// A straight run of road of the current city (task 7).
struct Segment {
    std::int32_t x0 = 0;  ///< first coordinate (the walking end of the cursor)
    std::int32_t y0 = 0;
    std::int32_t x1 = 0;  ///< second coordinate
    std::int32_t y1 = 0;
    std::int32_t dx = 0;  ///< unit step of the run
    std::int32_t dy = 0;
    std::uint8_t dir = 0;     ///< 0 +x, 1 +y, 2 -x, 3 -y
    std::int32_t length = 0;  ///< tiles - 1
    bool open = false;        ///< the run ends at a tile that is no road (a dead end)
};

/// The one building site search of a player.
struct Search {
    std::int32_t segment = 0;
    std::int32_t x = 0;  ///< cursor on the road
    std::int32_t y = 0;
    std::int32_t remaining = 0;
    std::int32_t ref_x = 0;  ///< reference point for the parity
    std::int32_t ref_y = 0;
    std::uint8_t radius = 0;
    std::uint32_t building = 0;       ///< Id of the building to place
    assets::ServiceBits service = 0;  ///< public buildings, the service bit they bring
    std::uint8_t slot = 0;
    std::int32_t phase = 0;
    std::int32_t best_x0 = 0;
    std::int32_t best_y0 = 0;
    std::int32_t best_x1 = 0;
    std::int32_t best_y1 = 0;
    std::int32_t best = 0;  ///< best score, 0 = nothing found
    std::int32_t extra = 0;
    std::int32_t rotation = 0;
    std::int32_t stub_x = -1;  ///< road tile to connect a farm, -1 none
    std::int32_t stub_y = -1;
    /// Open1602, task kClaimLand: the tile the new market should bring into the city's land, -1 none.
    std::int32_t target_x = -1;
    std::int32_t target_y = -1;
    /// Open1602: a farm with too little room for its fields that the found site gets instead of a
    /// new one (Rules::moving), its tile; -1 none.
    std::int32_t move_x = -1;
    std::int32_t move_y = -1;
};

/// Money and building material taken from a city while a building is planned.
/// The original takes them when it plans and gives them back right before the real build; Open1602
/// also gives them back when the plan is dropped.
struct Reservation {
    std::int64_t money = 0;
    std::uint32_t wood = 0;
    std::uint32_t bricks = 0;
    std::uint32_t tools = 0;
    std::uint32_t cannons = 0;
    std::uint16_t island = 0;  ///< the city the goods came from
    std::uint8_t city = 0;
    [[nodiscard]] bool empty() const noexcept {
        return money == 0 && wood == 0 && bricks == 0 && tools == 0 && cannons == 0;
    }
};

/// A connected area of free land found by the settlement scan.
struct Region {
    std::int32_t x0 = 0;
    std::int32_t y0 = 0;
    std::int32_t x1 = 0;
    std::int32_t y1 = 0;
    std::int32_t area = 0;
};

/// Founding a city.
struct Settlement {
    bool active = false;        ///< looking for an island
    bool failed = false;        ///< no island found
    std::uint64_t last_ms = 0;  ///< last settlement event
    std::int32_t need = 1800;   ///< free land the island must have, tiles
    std::int32_t floor = 300;
    std::uint32_t ship = 0;    ///< Ship::id, 0 = none
    std::uint16_t cursor = 0;  ///< island cursor
    std::uint32_t pass = 0;    ///< pirates: size class allowed this pass
    std::uint8_t crop = 0;     ///< crop (ware 45..51 or 2 for ore) the island must grow
    std::uint8_t previous_crop = 0;
    std::int32_t island = -1;  ///< island under test
    std::int32_t site_x = 0;   ///< where the Kontor goes
    std::int32_t site_y = 0;
    std::uint8_t site_rotation = 0;
    std::uint8_t retries = 0;
    bool sailing = false;         ///< the ship sails to the site
    std::vector<Region> regions;  ///< result of the area scan
    /// Open1602: game time from which `ship`, called home by an improved computer, loads for a
    /// colony: its expected arrival until it is home, 0 none.
    std::uint64_t load_ms = 0;
    bool load_food = false;  ///< Open1602: the load holds food instead of bricks
    /// Open1602 (G4b): the crop of the colony an improved computer plans (colony_plan), 0 none;
    /// kAnyCrop for one that grows food or cloth for its home city.
    std::uint8_t plan_crop = 0;
    std::uint64_t plan_ms = 0;    ///< game time the plan was made; a change of crop keeps it
    std::uint32_t plan_ship = 0;  ///< the ship kept for it (no supply runs), 0 none yet
};

/// Settlement::plan_crop of a colony for food or cloth its home island has no room for.
inline constexpr std::uint8_t kAnyCrop = std::numeric_limits<std::uint8_t>::max();

/// A castle the computer recruits in.
struct CastleEntry {
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint16_t rally_x = 0;  ///< the Kontor of the city: released units walk there
    std::uint16_t rally_y = 0;
};

/// An attack being planned against one owner. Open1602 never planned
/// one; state version 1 kept an empty list of them per computer, which a loader reads and drops.
struct AttackPlan {
    bool active = false;
    std::uint16_t island = 0;
    std::uint8_t city = 0;
    std::uint32_t ship = 0;
    std::vector<GuardPost> targets;  ///< markets or the Kontor of the target city
    std::uint8_t phase = 0;
    std::int32_t cursor = 0;
    struct Candidate {
        std::int32_t x = 0;  ///< world tile
        std::int32_t y = 0;
        std::uint8_t flag = 0;
    };
    std::vector<Candidate> candidates;  ///< at most 16
    std::int32_t best_x = 0;
    std::int32_t best_y = 0;
    std::int32_t best_score = 10000;
    std::uint8_t best_flag = 0;
};

/// What a computer player has its ship doing: mission, parameter or cooldown, counter (saved in
/// SHIP4 +0x24, +0x3E, +0x40).
/// Open1602: ship missions by name where improved computers' code needs them (ShipNote::mission).
inline constexpr std::uint8_t kMissionShell = 3;    ///< shelling a Kontor (raid_outpost)
inline constexpr std::uint8_t kMissionLanding = 7;  ///< troops aboard, sailing to the beach
inline constexpr std::uint8_t kMissionBreach = 11;  ///< shooting a gap into a walled coast
inline constexpr std::uint8_t kMissionFetch = 12;   ///< fetching soldiers stranded on an island (param)
// A surprise mission remembers the original owner in the high byte above the city key.
inline constexpr std::uint8_t kMissionStage = 13;
inline constexpr std::uint8_t kMissionSurprise = 14;
inline constexpr std::uint8_t kMissionTakeover = 15;  ///< a Kontor on the ruin of a razed city (city_param)
/// Meeting a hostile fleet off an own island (param), or lying at its Kontor while it cannot be beaten.
inline constexpr std::uint8_t kMissionDefend = 16;
/// An attack sails with more soldiers aboard than this, else it is called off.
inline constexpr std::uint32_t kFewSoldiers = 3;
/// The soldiers a colony keeps while its garrison goes to a war on an enemy team.
inline constexpr std::size_t kColonyGuard = kFewSoldiers + 1;
/// From this many soldiers on a party storms towers with the bare number they take.
inline constexpr std::size_t kStormParty = 8;

struct ShipNote {
    std::uint32_t id = 0;       ///< Ship::id
    std::uint8_t mission = 0;   ///< 0 idle, 1 fetch troops, 2 go home, 3 shell an outpost, 5..9 attack,
                                ///< 10 explore an island, 11 breach a walled coast, 12 fetch stranded
                                ///< soldiers, 13/14 surprise attack, 15 take a razed city over,
                                ///< 16 fleet defense (improved computers)
    std::uint32_t param = 0;    ///< mission parameter (target city, owner)
    std::uint8_t counter = 0;   ///< tries left, or patrol stops left
    std::uint8_t cooldown = 0;  ///< logistics passes before the next job
    bool patrol = false;        ///< sails a patrol around `patrol_island`
    std::uint16_t patrol_island = 0;
    std::uint8_t last_stop = 0;  ///< route stop at the last look (patrol stops are counted)
    bool supply = false;         ///< on a supply run home: its goods are for the home city
};

/// Island clock of the soldier controller (* island). State version 1 also had a
/// state byte that nothing read.
struct IslandWatch {
    std::uint64_t next_ms = 0;
};

/// Open1602, improved computers below the hardest level: what a fight showed of a warship's
/// cannons, which nobody sees otherwise. Fights at sea are in everyone's sight, so one record
/// serves every computer. It holds until the ship is seen at its owner's Kontor, where cannons are
/// mounted.
struct Sighting {
    std::uint32_t ship = 0;           ///< Ship::id
    std::uint8_t armed = 0;           ///< at least this many cannons (it fired); 0: not seen firing
    bool unarmed = false;             ///< shot at in its range, it never fired back
    std::uint64_t challenged_ms = 0;  ///< when it was shot at so (0: not waiting)
};

/// One computer player (or the pirates).
/// Open1602, improved computers: how a computer plays (its character, drawn once per game) and
/// what it is after for now (its goal and its stance towards each player), chosen by the strategy
/// planner (ai_strategy.cpp).
namespace character {
inline constexpr std::uint8_t kNone = 0;       ///< not drawn yet
inline constexpr std::uint8_t kTrader = 1;     ///< economy and diplomacy
inline constexpr std::uint8_t kConqueror = 2;  ///< military might
inline constexpr std::uint8_t kSettler = 3;    ///< land and colonies
inline constexpr std::uint8_t kAggressor = 4;  ///< many colonies and surprise wars (ai_tables.hpp)
/// A capital of many residents (docs/industrialist.md). The highest character a save or a seat may hold.
inline constexpr std::uint8_t kIndustrialist = 5;

/// The character whose decisions `c` takes: the industrialist the settler's until it has its own,
/// as the settler too may grow every city (docs/industrialist.md). Never the
/// aggressor's: its state and decisions stay with kAggressor (Engine::aggressor).
constexpr std::uint8_t decides_as(std::uint8_t c) noexcept {
    return c == kIndustrialist ? kSettler : c;
}
}  // namespace character

namespace goal {
inline constexpr std::uint8_t kEconomy = 0;   ///< build up the cities
inline constexpr std::uint8_t kMilitary = 1;  ///< arm against a threat or for a war
inline constexpr std::uint8_t kGold = 2;      ///< get gold for the aristocrats
inline constexpr std::uint8_t kLand = 3;      ///< found colonies
}  // namespace goal

namespace stance {
inline constexpr std::uint8_t kNeutral = 0;
inline constexpr std::uint8_t kPartner = 1;   ///< friendly: trade, peace
inline constexpr std::uint8_t kPressure = 2;  ///< weaker and near: armed against, no new peace offered
inline constexpr std::uint8_t kHostile = 3;   ///< at war or angry
}  // namespace stance

struct Strategy {
    std::uint8_t character = character::kNone;
    std::uint8_t goal = goal::kEconomy;
    std::uint64_t next_ms = 0;          ///< game time of the next look
    std::uint64_t goal_ms = 0;          ///< game time the goal was last changed
    std::vector<std::uint8_t> stances;  ///< by player
    // The war plan (state 11): whom it attacks, since when, when it looks again whether the war
    // gets anywhere, how often it did not, and the target's measure at the last look.
    PlayerId war_target = kNoPlayer;
    std::uint64_t war_since_ms = 0;
    std::uint64_t war_check_ms = 0;
    std::uint8_t war_fails = 0;
    std::uint32_t war_measure = 0;
    std::uint64_t war_ended_ms = 0;   ///< when its last war ended: no new one for a while
    std::uint64_t raid_until_ms = 0;  ///< one window for a cash-backed raid, including staging and travel
    bool raid = false;                ///< one landing, offer peace at the first war review
    bool war_arming = false;          ///< it arms for a war (state 13)
    /// Open1602 (Merlin, 2026-11-24): the islands a city of which dissolved while the computer's
    /// soldiers fought there; it may settle them above its city limit (state 16).
    std::vector<std::uint16_t> freed_islands;
    /// Open1602 (feedback 16, K5): the soldiers its war lacks at home to storm the towers of the
    /// war target's city war_party_city (city_param) that no fleet of its wrecks; it arms for them
    /// (army_target) until an attack starts or the war ends (state 17).
    std::uint16_t war_party = 0;
    std::uint32_t war_party_city = 0;
    /// Open1602 (feedback 17, K2): the attacks it started, by city (city_param) and game time, that
    /// landed no soldier against the city's owner since; it leaves a city with kAttackTries of them
    /// within kAttackTriesMs be (attack_ok), as a ship turned home some 50 times from one (state 18).
    std::vector<std::pair<std::uint32_t, std::uint64_t>> attack_tries;
    /// Open1602 (P1.8): the asks for help it got, by ally * kHelpKey + enemy and game time; it joins a
    /// war on an ally only when asked, as a player learns of it only from the ally's message (state 19).
    std::vector<std::pair<std::uint32_t, std::uint64_t>> help_asks;
    /// Open1602: the asks for help it made, as help_asks, until the ally fights the enemy too or
    /// kHelpMs are over: its trust in the ally rises or falls by that (state 26).
    std::vector<std::pair<std::uint32_t, std::uint64_t>> asks_made;
    /// Open1602 (feedback 19): the partners it withdrew an alliance offer from, by game time; it
    /// offers them none again for an hour (state 20).
    std::vector<std::pair<std::uint32_t, std::uint64_t>> offers_withdrawn;
    /// Open1602: the players that appeased the aggressor, while the peace it offered each is not
    /// signed yet: no new attack on them meanwhile, and a computer signs that offer (state 22).
    std::vector<PlayerId> appeased;
    /// Industrialist: the players that declared war on it while it fought another, until a war of its
    /// own with them ends. The event of the declaration does not serve: it counts only since the last
    /// war ended (retaliates), and newer events push it out (state 31).
    std::vector<PlayerId> grievances;
};

struct AiPlayer {
    PlayerId player = kNoPlayer;
    bool pirates = false;
    std::int32_t t_main = 0;          ///< game ms to the next step
    std::int32_t t_10s = 20000;       ///< logistics
    std::int32_t t_6s = 3000;         ///< recruiting; pirates: their own clock
    std::uint64_t init_ms = 0;        ///< game time of the last (re)initialisation
    std::uint64_t refresh_ms = 0;     ///< game time of the last refresh of task 5
    std::uint32_t cities = 0;         ///< own cities (at init, +1 founding, -1 abandoning)
    std::uint32_t surveyed = 0;       ///< cities surveyed by task 8 since the init
    std::vector<std::uint8_t> stack;  ///< task ids, at most 256, no duplicates
    std::int32_t budget = 0;          ///< pushes left in this city visit
    Settlement settle;
    bool colony_failed = false;  ///< the island search failed since the init (S-097)
    // The current city.
    bool has_city = false;
    std::uint16_t island = 0;
    std::uint8_t city = 0;
    bool has_plan = false;          ///< some city was visited since the init
    std::uint32_t city_cursor = 0;  ///< round robin over the world's cities
    bool home_valid = false;
    std::uint16_t home_island = 0;
    std::uint8_t home_city = 0;
    bool skip_layout = false;
    std::uint8_t max_stage = 0;             ///< highest stage any city reached
    std::uint8_t score = 0;                 ///< development score 0..4
    std::array<bool, kAllSlots> present{};  ///< the player has a building of slot k
    std::vector<CityPlan> plans;            ///< the city records
    // Building
    Search search;
    std::vector<Segment> segments;
    Reservation reserved;
    // Own shipyard
    bool yard_valid = false;
    bool yard_wanted = false;  ///< Open1602 (GB-2): the 10-s logistics asked for a yard (state 3)
    /// Open1602: drawn at random once per game and computer, how it plans its towns (town_style());
    /// 0 until the first town plan draws it (state 8).
    std::uint32_t town_seed = 0;
    std::uint16_t yard_island = 0;
    std::uint16_t yard_x = 0;
    std::uint16_t yard_y = 0;
    // Military
    std::optional<std::uint16_t> castle_island;
    std::vector<CastleEntry> castles;
    std::uint8_t castle_cursor = 0;
    std::uint32_t recruit_cursor = 0;
    std::uint32_t target_cursor = 0;
    std::vector<std::int32_t> previous_mood;  ///< by player
    std::uint32_t diplomacy_ms = 0;           ///< game time since the last diplomacy pass
    std::vector<std::uint8_t> seen_treaties;  ///< peace and trade towards each player at the last look
    bool diplomacy_due = false;               ///< a treaty changed: the next tick looks again
    // Ships
    std::vector<ShipNote> ships;
    /// Not saved: where Engine::note() last found a ship in `ships`, checked before it is used
    /// (`ships` may have been reordered or shortened since). Only looked up, never walked.
    std::unordered_map<std::uint32_t, std::uint32_t> ship_slots;
    /// Not saved: by city (island, index), what shed_producers last logged as kept standing in
    /// debt, logged again only when it changes.
    struct DebtKept {
        std::uint32_t standing = 0;  ///< kept standing because their ware sold
        std::uint32_t farms = 0;     ///< farms with fields kept standing
    };
    std::map<std::pair<std::uint16_t, std::uint8_t>, DebtKept> debt_kept;
    std::int32_t fleet_target = 0;  ///< pirates: the last new ship is armed
    std::int32_t ships_per_city = 1;
    /// Open1602, improved computers: game time the fleet target last held; it falls only ten
    /// minutes later, so that it does not follow every ton of the stock (state 9).
    std::uint64_t fleet_ms = 0;
    /// Open1602, improved computers: the islands a city was given up on, with the game time; the
    /// island search passes them over for a while (state 9).
    std::vector<std::pair<std::uint16_t, std::uint64_t>> left_islands;
    /// Open1602, improved computers: the strategy planner's choices (state 10).
    Strategy strategy;
};

/// Whether `p` has a timber outpost (stage::kTimber) or its founding trip under way: what an older
/// version does not know (kStateWithTimber).
[[nodiscard]] inline bool holds_timber(const AiPlayer& p) {
    return (p.settle.active && p.settle.crop == assets::ware::kTree) ||
           std::ranges::any_of(p.plans, [](const CityPlan& r) { return r.stage == stage::kTimber; });
}

/// Everything of all computer players.
struct State {
    std::vector<AiPlayer> players;     ///< one per computer or pirate player
    std::uint8_t max_score = 0;        ///< highest development score of all
    std::vector<IslandWatch> islands;  ///< by island
    std::uint32_t island_cursor = 0;
    bool initialised = false;
    std::vector<Sighting> sightings;  ///< by ship, in the order seen
};

}  // namespace o1602::sim::ai
