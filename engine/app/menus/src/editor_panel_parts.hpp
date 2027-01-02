// SPDX-License-Identifier: GPL-3.0-or-later
// What the files of EditorPanel share: the ids of its buttons and the measures of its pages.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "editor_panel.hpp"

#include "o1602/ui/form.hpp"

namespace o1602::app {

using Id = ui::Form::Id;
using Tone = ui::Form::Tone;
using ui::Align;
using ui::Rect;

// The page of the document.
inline constexpr Id kNew = 1;
inline constexpr Id kOpen = 2;
inline constexpr Id kSave = 3;
inline constexpr Id kSaveAs = 4;
inline constexpr Id kUndo = 5;
inline constexpr Id kRedo = 6;
inline constexpr Id kClose = 7;
inline constexpr Id kView = 8;
inline constexpr Id kCheck = 9;
// The other pages.
inline constexpr Id kCancel = 10;
inline constexpr Id kCreate = 11;
inline constexpr Id kSize = 12;
inline constexpr Id kIslands = 13;
inline constexpr Id kPlayers = 14;
inline constexpr Id kReroll = 15;
inline constexpr Id kField = 16;
inline constexpr Id kStore = 17;
inline constexpr Id kPrevious = 18;
inline constexpr Id kNext = 19;
inline constexpr Id kBack = 20;
inline constexpr Id kIslandPage = 21;
inline constexpr Id kShape = 22;
inline constexpr Id kClimate = 23;
inline constexpr Id kIslandSize = 24;
inline constexpr Id kOtherIsland = 25;
inline constexpr Id kPlace = 26;
inline constexpr Id kMove = 40;
inline constexpr Id kRotate = 41;
inline constexpr Id kCopy = 42;
inline constexpr Id kRemove = 43;
inline constexpr Id kStopPlacing = 44;
inline constexpr Id kWorldSizePage = 45;
inline constexpr Id kWidthLess = 46;
inline constexpr Id kWidthMore = 47;
inline constexpr Id kHeightLess = 48;
inline constexpr Id kHeightMore = 49;
inline constexpr Id kFitSize = 50;
inline constexpr Id kApplySize = 51;
inline constexpr Id kFertilityPage = 52;
inline constexpr Id kSelectionPage = 53;
inline constexpr Id kSaveIsland = 54;
inline constexpr Id kLoadIsland = 55;
inline constexpr Id kPlaceholderClimate = 56;
inline constexpr Id kPlaceholderSize = 57;
inline constexpr Id kTerrainPage = 58;
inline constexpr Id kFirstCrop = 60;  ///< + the index into kCropWares
inline constexpr Id kTerrainTool = 70;
inline constexpr Id kTerrainGroup = 71;
inline constexpr Id kTerrainPiece = 72;
inline constexpr Id kTerrainRotation = 73;
inline constexpr Id kTerrainBrush = 74;
inline constexpr Id kTerrainCopy = 75;
inline constexpr Id kTerrainTurn = 76;
inline constexpr Id kTerrainMirror = 77;
inline constexpr Id kTerrainSmaller = 78;      ///< the brush a size smaller
inline constexpr Id kTerrainBigger = 79;       ///< the brush a size bigger
inline constexpr Id kTerrainShape = 173;       ///< the brush's shape
inline constexpr Id kTerrainSlider = 174;      ///< the brush's size slid
inline constexpr Id kTerrainPasteWater = 175;  ///< whether a paste lays the copy's water too
inline constexpr Id kTerrainOpenEdge = 1120;   ///< Land: up to the map's edge without a coast, or not
inline constexpr Id kCityTradePage = 188;
inline constexpr Id kTradeSell = 176;   ///< the ware sold, or no longer
inline constexpr Id kTradeBuy = 177;    ///< the ware bought, or no longer
inline constexpr Id kTradeReset = 178;  ///< the city's trade as its owner starts with it
inline constexpr Id kTradeBack = 179;   ///< from a ware back to the page "Trade"
inline constexpr Id kPriceLess = 184;   ///< the ware's price: left 10, right 1 gold
inline constexpr Id kPriceMore = 185;
inline constexpr Id kAmountLess = 186;  ///< what the city keeps or buys up to: left 10 t, right 1 t
inline constexpr Id kAmountMore = 187;
inline constexpr Id kRouteKeepLess = 1276;  ///< what trade routes leave: left 10 t, right 1 t
inline constexpr Id kRouteKeepMore = 1277;
inline constexpr Id kObjectsPage = 59;
inline constexpr Id kObjectsTool = 80;
inline constexpr Id kObjectsGroup = 81;
inline constexpr Id kObjectsPiece = 82;
inline constexpr Id kObjectsRotation = 83;
inline constexpr Id kObjectsOwner = 84;
inline constexpr Id kObjectsTakeLand = 1121;  ///< Territory: which way the left button paints
inline constexpr Id kFirstOverlay = 30;       ///< + EditorOverlay
inline constexpr Id kLandscape = 85;
inline constexpr Id kCityNamePage = 86;
inline constexpr Id kCityGoodsPage = 87;
inline constexpr Id kCityOwner = 88;
inline constexpr Id kCitySelection = 89;  ///< back from a city's page to the selection
inline constexpr Id kPlayersPage = 90;
inline constexpr Id kPlayerSlot = 91;
inline constexpr Id kPlayerRole = 92;
inline constexpr Id kPlayerColour = 93;
inline constexpr Id kPlayerMoney = 94;
inline constexpr Id kPlayerMonuments = 95;
inline constexpr Id kPlayerArches = 96;
inline constexpr Id kPlayerNamePage = 97;
inline constexpr Id kPlayerAdd = 98;
inline constexpr Id kPlayerRemove = 99;
inline constexpr Id kPlayersBack = 160;  ///< back from a player's name to the page "Players"
inline constexpr Id kRelationsPage = 161;
inline constexpr Id kRelationPartner = 162;
inline constexpr Id kRelationPeace = 163;
inline constexpr Id kRelationTrade = 164;
inline constexpr Id kRelationAlliance = 189;
inline constexpr Id kRulesPage = 165;
inline constexpr Id kRulesOwn = 166;       ///< the scenario's own settings, or the player's
inline constexpr Id kRulesOriginal = 167;  ///< all as in the original
inline constexpr Id kRulesOpen1602 = 168;  ///< all as Open1602 has them
inline constexpr Id kRandomPage = 169;
inline constexpr Id kRandomBack = 170;     ///< from the random elements to the rules
inline constexpr Id kRandomRoll = 171;     ///< the dice preview, or another roll of it
inline constexpr Id kPreviewEnd = 172;     ///< from the dice preview back to the plan
inline constexpr Id kFirstGoodLess = 120;  ///< + the row on the page "Stock"
inline constexpr Id kFirstGoodMore = 140;  ///< + the row on the page "Stock"

inline constexpr Id kFirstRow = 100;         ///< + the row on the page
inline constexpr Id kTabPlayers = 180;       ///< the players dialog's tab of the players
inline constexpr Id kTabRelations = 181;     ///< the players dialog's tab of the diplomacy
inline constexpr Id kColumnsBack = 182;      ///< the diplomacy table's columns before
inline constexpr Id kColumnsOn = 183;        ///< the diplomacy table's columns after
inline constexpr Id kGoalsPage = 200;        ///< the dialog of the scenario's missions
inline constexpr Id kMissionAdd = 201;       ///< a new mission
inline constexpr Id kMissionRemove = 202;    ///< the mission shown taken away
inline constexpr Id kMissionTextPage = 203;  ///< the mission's text to type
inline constexpr Id kGoalsBack = 204;        ///< from the mission's text back to its goals
inline constexpr Id kScenarioPage = 205;     ///< the dialog of the scenario's description
inline constexpr Id kMissionTab = 210;       ///< + the mission (the tabs of the dialog "Goals")
inline constexpr Id kMissionHolder = 230;    ///< + the player slot holding the mission shown

inline constexpr Id kMarkerRename = 260;     ///< the selected marker's name to type
inline constexpr Id kMarkerRemove = 261;     ///< the selected marker taken away
inline constexpr Id kMarkerBack = 262;       ///< from the marker's name back to the markers
inline constexpr Id kScriptLoad = 263;       ///< the list of scripts to load
inline constexpr Id kScriptReload = 264;     ///< the script read again from its file
inline constexpr Id kScriptRemove = 265;     ///< the scenario without a script
inline constexpr Id kScriptBack = 266;       ///< from the list of scripts back to the dialog
inline constexpr Id kPlayerFaction = 267;    ///< the faction of the slot shown
inline constexpr Id kPackagesPage = 268;     ///< the packages the scenario needs
inline constexpr Id kPackageSavePage = 269;  ///< saving as a package's scenario
inline constexpr Id kPackageChoice = 270;    ///< the package to save into
inline constexpr Id kScenarioBack = 271;     ///< from the packages back to the scenario's dialog
inline constexpr Id kCampaignChoice = 272;   ///< the campaign shown, or a new one
inline constexpr Id kCampaignAdd = 273;      ///< the scenario as the campaign's next part
inline constexpr Id kCampaignRemove = 274;   ///< the scenario, the campaign's last part, taken out
inline constexpr Id kTabNeutrals = 275;      ///< the players dialog's tab of the natives, pirates, trader
inline constexpr Id kNeutralsPage = 276;     ///< the page of the natives, pirates and trader (column)
inline constexpr Id kNeutralCell = 280;      ///< + the NeutralColumn of the slot shown (column)
// The page "Music and sound".
inline constexpr Id kSoundMusic = 290;    ///< the music on or off
inline constexpr Id kSoundEffects = 291;  ///< the effects on or off
inline constexpr Id kMusicLess = 292;
inline constexpr Id kMusicSlider = 293;
inline constexpr Id kMusicMore = 294;
inline constexpr Id kEffectsLess = 295;
inline constexpr Id kEffectsSlider = 296;
inline constexpr Id kEffectsMore = 297;
inline constexpr Id kSoundTest = 298;
inline constexpr Id kRandomFertility = 299;  ///< the selected island's crops rolled at the start, or not

inline constexpr Id kCheckLine = 10000;  ///< + the line of the check list (a line that leads somewhere): the last ids
inline constexpr Id kRecent = 190;       ///< + the object placed lately (the page "Objects")
inline constexpr Id kShipCargoPage = 1000;  ///< the selected ship's holds
inline constexpr Id kFirstHoldWare = 1010;  ///< + the hold on the page "Cargo": its ware
inline constexpr Id kFirstHoldLess = 1030;  ///< + the hold: fewer tons
inline constexpr Id kFirstHoldMore = 1050;  ///< + the hold: more tons

inline constexpr Id kShipRoutePage = 1070;   ///< the selected ship's trade route
inline constexpr Id kRouteActive = 1071;     ///< the route runs from the start, or not
inline constexpr Id kRouteStop = 1072;       ///< the stop the page "Route" shows
inline constexpr Id kRouteTarget = 1073;     ///< the stop's city
inline constexpr Id kFirstRouteWare = 1080;  ///< + the entry of the stop: its ware
inline constexpr Id kFirstRouteMode = 1090;  ///< + the entry: loads or unloads
inline constexpr Id kFirstRouteLess = 1100;  ///< + the entry: fewer tons
inline constexpr Id kFirstRouteMore = 1110;  ///< + the entry: more tons

inline constexpr Id kUnitPatrol = 1130;         ///< the selected unit's patrol: where to, on the map
inline constexpr Id kUnitPatrolOff = 1131;      ///< the selected unit's patrol ended
inline constexpr Id kShipNamePage = 1132;       ///< the selected ship's or cart's name
inline constexpr Id kShipSale = 1133;           ///< the selected ship offered for sale, or no longer
inline constexpr Id kShipCannonsLess = 1134;    ///< one mounted cannon fewer
inline constexpr Id kShipCannonsMore = 1135;    ///< one mounted cannon more
inline constexpr Id kPlayerMoneyPage = 1136;    ///< the page that types a player's starting money
inline constexpr Id kTabAttitude = 1137;        ///< the players dialog's tab of the computers' attitude
inline constexpr Id kAttitudePage = 1138;       ///< the page of the computers' attitude (column)
inline constexpr Id kCampaignOrder = 1139;      ///< the campaign's parts all open, or one after the other
inline constexpr Id kAttitudeCell = 1140;       ///< + the AttitudeColumn of the slot shown (column)
inline constexpr Id kAttitudeTable = 1150;      ///< + kAttitudeColumns * the row + the column of the table
inline constexpr Id kShipPriceLess = 1240;      ///< the offer's price 10 % lower (right button: the type's own)
inline constexpr Id kShipPriceMore = 1241;      ///< the offer's price 10 % higher (right button: the type's own)
inline constexpr Id kPlayerUnlock = 1242;       ///< the stage a player's buildings are open to from the start
inline constexpr Id kPlayerUnlockTable = 1250;  ///< + the row of the players' table: its unlock stage
inline constexpr Id kMarkerShipStart = 1270;    ///< the selected point marker made a further start place of ships
inline constexpr Id kShipOwner = 1271;          ///< the selected ship to another owner
inline constexpr Id kPlaceAnother = 1272;       ///< another placeholder like the one selected
inline constexpr Id kHoldEmpty = 1273;          ///< the hold emptied (the page of its ware)
inline constexpr Id kHoldBack = 1274;           ///< from a hold's ware back to the page "Cargo"
inline constexpr Id kPlayerTeam = 1275;         ///< the team of the slot shown (column)
inline constexpr Id kFirstHoldChoice = 1280;    ///< + the good of hold_goods()

inline constexpr Id kPlayerTable = 300;  ///< + 8 * the row + the column of the players' table

inline constexpr Id kRelationTable = 500;  ///< + 16 * the row + the column of the diplomacy table

inline constexpr Id kTeamTable = 760;  ///< + the row of the diplomacy table: its player's team

inline constexpr Id kNeutralTable = 430;  ///< + kNeutralColumns * the row + the column of the table "Others"

inline constexpr std::int32_t kButtonH = 30;
inline constexpr std::int32_t kGap = 6;
inline constexpr std::int32_t kLine = 24;
inline constexpr std::int32_t kRowH = 24;
inline constexpr std::int32_t kNote = 80;  ///< a note of up to four lines

/// The next number of a simple generator (Knuth's MMIX constants): another world, another island.
std::uint64_t next_seed(std::uint64_t seed);

std::string count(std::size_t n);

/// The next value of a cycle of `n` values, forward or back.
std::size_t step(std::size_t value, std::size_t n, bool forward);

/// A starting money as typed: digits, a minus in front for a debt, within the editor's range.
std::optional<std::int32_t> typed_money(std::string_view text);

}  // namespace o1602::app
