// SPDX-License-Identifier: GPL-3.0-or-later
// What the computer players grow a crop for (ai_crops.hpp): the building table says which good
// comes of it, so a package that changes a plantation or a workshop is followed.
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../../engine/sim/src/ai/ai_crops.hpp"
#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/sim/game_data.hpp"

using namespace o1602;

namespace {

/// A record of a producer: `kind` of HAUS_PRODTYP, `ware` from `raw`.
std::string producer(std::uint32_t number, std::int32_t kind, std::uint8_t ware, std::uint8_t raw) {
    return "  @Nummer: " + std::to_string(number) + "\n  Id: " + std::to_string(21000 + number) +
           "\n  Kind: 14\n  Gfx: " + std::to_string(number) +
           "\n  Size: 2, 2\n  Objekt: HAUS_PRODTYP\n    Kind: " + std::to_string(kind) +
           "\n    Ware: " + std::to_string(ware) + "\n    Rohstoff: " + std::to_string(raw) +
           "\n    Prodmenge: 1\n    Rohmenge: 1\n    Interval: 20\n  EndObj\n";
}

constexpr std::uint32_t kTobaccoShop = 21001;

/// A tobacco and a sugar plantation with their workshops, a wine farm, cotton, sheep and a mill for the wool.
assets::BuildingTable table_of_farms() {
    using namespace sim;
    const std::string records = producer(0, prod::kFarm, ware::kTobacco, ware::kTobaccoField) +
                                producer(1, prod::kWorkshop, ware::kTobaccoGoods, ware::kTobacco) +
                                producer(2, prod::kFarm, ware::kAlcohol, ware::kWineField) +
                                producer(3, prod::kFarm, ware::kSugar, ware::kSugarField) +
                                producer(4, prod::kWorkshop, ware::kAlcohol, ware::kSugar) +
                                producer(5, prod::kFarm, ware::kWool, ware::kCottonField) +
                                producer(6, prod::kPasture, ware::kWool, ware::kGrass) +
                                producer(7, prod::kWorkshop, ware::kCloth, ware::kWool);
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    auto t = assets::BuildingTable::from_cod(assets::cod::parse("Objekt: HAUS\n" + records + "EndObj\n", types));
    REQUIRE(t.ok());
    assets::ResidentClass people;
    for (const std::uint8_t w : {ware::kTobaccoGoods, ware::kAlcohol, ware::kCloth}) {
        people.needs.push_back({w, 1});
    }
    t->set_resident_classes({people});
    return std::move(t).value();
}

sim::ai::Crop crop(const assets::BuildingTable& t, std::uint8_t field) {
    const std::vector<sim::ai::Crop> all = sim::ai::crops_of(t);
    const auto it = std::ranges::find(all, field, &sim::ai::Crop::field);
    REQUIRE(it != all.end());
    return *it;
}

}  // namespace

TEST_CASE("ai: a crop's good is the table's, straight from the farm or through a workshop") {
    const assets::BuildingTable t = table_of_farms();
    CHECK(crop(t, sim::ware::kWineField).good == sim::ware::kAlcohol);
    CHECK(crop(t, sim::ware::kSugarField).harvest == sim::ware::kSugar);
    CHECK(crop(t, sim::ware::kSugarField).good == sim::ware::kAlcohol);
    CHECK(crop(t, sim::ware::kTobaccoField).good == sim::ware::kTobaccoGoods);
    CHECK(crop(t, sim::ware::kCottonField).good == sim::ware::kCloth);
    CHECK(crop(t, sim::ware::kCocoaField).good == 0);  // no farm of the table grows it
}

TEST_CASE("ai: the goods only crops bring leave out cloth, whose wool comes from sheep too") {
    const std::vector<sim::ai::CropGood> goods = sim::ai::crop_goods(sim::ai::crops_of(table_of_farms()));
    REQUIRE(goods.size() == 2);
    CHECK(goods[0].good == sim::ware::kAlcohol);
    const std::vector<std::uint8_t> wine_first{sim::ware::kWineField, sim::ware::kSugarField};
    CHECK(goods[0].fields == wine_first);
    CHECK(goods[1].good == sim::ware::kTobaccoGoods);
}

TEST_CASE("ai: a package that gives a workshop another good changes what its crop is grown for") {
    assets::BuildingTable t = table_of_farms();
    t.by_id(kTobaccoShop)->ware = sim::ware::kCloth;
    CHECK(crop(t, sim::ware::kTobaccoField).good == sim::ware::kCloth);
    // Without a class that asks for it, the workshop's good still counts.
    t.set_resident_classes({});
    CHECK(crop(t, sim::ware::kSugarField).good == sim::ware::kAlcohol);
}

TEST_CASE("ai: a building of the natives says nothing about what a crop is grown for") {
    // The natives of the original make tobacco goods straight from the field.
    assets::BuildingTable t = table_of_farms();
    assets::BuildingType natives = *t.by_id(kTobaccoShop);
    natives.raw_ware = sim::ware::kTobaccoField;
    natives.native = true;
    REQUIRE(t.add(natives).ok());
    CHECK(crop(t, sim::ware::kTobaccoField).harvest == sim::ware::kTobacco);
    CHECK(crop(t, sim::ware::kTobaccoField).good == sim::ware::kTobaccoGoods);
}
