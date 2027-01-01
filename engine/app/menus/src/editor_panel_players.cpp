// SPDX-License-Identifier: GPL-3.0-or-later
// EditorPanel: the players' dialog: players, diplomacy, attitude, natives, pirates and trader.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

#include "editor_panel.hpp"
#include "editor_panel_parts.hpp"

#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

constexpr std::size_t kTableRows = 16;

constexpr std::size_t kTableSide = 16;

constexpr std::size_t kNeutralRows = 13;

/// The unlock stages a player's buildings can be open to from the start (editor::kMaxUnlockStage + 1).
constexpr std::size_t kUnlockStages = 6;

/// A player's unlock stage (EditorPlayer::unlock_stage) as the page shows it.
std::string unlock_text(std::int8_t stage) {
    if (stage < 0 || static_cast<std::size_t>(stage) >= kUnlockStages) {
        return ui::tr("editor.players.unlock.own");
    }
    return ui::tr("editor.players.unlock." + std::to_string(stage));
}

/// The values of the page "Others", each a column of its table.
enum NeutralColumn : std::size_t {
    kNativesStanding,  ///< war, peace, trade
    kNativesGoodwill,
    kPiratesStanding,  ///< war, peace, lasting peace
    kPiratesTrade,     ///< the player's ships trade at their nests
    kTraderCalls,      ///< the trader calls at the player's Kontors
    kNeutralColumns
};

constexpr std::array<const char*, kNeutralColumns> kNeutralHeads = {
    "editor.neutrals.natives", "editor.neutrals.goodwill", "editor.neutrals.pirates", "editor.neutrals.pirate_trade",
    "editor.neutrals.trader"};

EditorNeutral party_of(std::size_t column) noexcept {
    return column <= kNativesGoodwill ? EditorNeutral::Natives
           : column <= kPiratesTrade  ? EditorNeutral::Pirates
                                      : EditorNeutral::Trader;
}

/// The party's place in EditorModel::neutrals, none if the world does not have it.
std::optional<std::size_t> neutral_index(const EditorModel& model, EditorNeutral party) {
    const auto it = std::find(model.neutrals.begin(), model.neutrals.end(), party);
    return it == model.neutrals.end()
               ? std::nullopt
               : std::optional<std::size_t>(static_cast<std::size_t>(it - model.neutrals.begin()));
}

/// The columns of the page "Others" the world has a party for, in their order.
std::vector<std::size_t> neutral_columns(const EditorModel& model) {
    std::vector<std::size_t> columns;
    for (std::size_t c = 0; c < kNeutralColumns; ++c) {
        if (neutral_index(model, party_of(c))) {
            columns.push_back(c);
        }
    }
    return columns;
}

EditorPlayer::Towards towards(const EditorModel& model, const EditorPlayer& p, EditorNeutral party) {
    const std::optional<std::size_t> i = neutral_index(model, party);
    return i && *i < p.towards.size() ? p.towards[*i] : EditorPlayer::Towards{};
}

/// The goodwills a click steps through; one between them goes to the next or the one before.
/// The starting money a player can have, as the editor's (editor::kMinStartMoney, kMaxStartMoney).
constexpr std::int32_t kMinMoney = -99'000;
constexpr std::int32_t kMaxMoney = 9'999'000;

/// The values of the page "Attitude", each a column of its table: when a computer grows cross
/// (sim::ScenarioSwitches; the original editor's lower and upper bounds of the mood).
enum AttitudeColumn : std::size_t {
    kOwnDevelopmentColumn,    ///< cross with everyone while its own best city is below a level
    kRivalDevelopmentColumn,  ///< cross with a human whose best city is beyond a level
    kOwnSizeColumn,           ///< cross with the humans while it has fewer inhabitants
    kRivalSizeColumn,         ///< cross with a human who has more inhabitants
    kFirstIslandColumn,       ///< Open1602: where it founds its first city (sim::FirstIsland)
    kStrengthColumn,          ///< Open1602: how strong it plays (sim::Player::ai_level)
    kAttitudeColumns
};

constexpr std::array<const char*, kAttitudeColumns> kAttitudeHeads = {
    "editor.attitude.own_level",    "editor.attitude.rival_level",  "editor.attitude.own_people",
    "editor.attitude.rival_people", "editor.attitude.first_island", "editor.attitude.strength"};

constexpr std::array<std::uint32_t, kAttitudeColumns> kAttitudeFlag = {sim::scenario_flag::kOwnDevelopment,
                                                                       sim::scenario_flag::kRivalDevelopment,
                                                                       sim::scenario_flag::kOwnSize,
                                                                       sim::scenario_flag::kRivalSize,
                                                                       0,
                                                                       0};

/// The development thresholds a click steps through: each class and its half (32 a class).
constexpr std::array<std::uint8_t, 10> kDevelopmentSteps = {0, 16, 32, 48, 64, 80, 96, 112, 128, 144};
/// The inhabitants' thresholds a click steps through.
constexpr std::array<std::uint16_t, 13> kInhabitantSteps = {50,   100,  200,  300,  500,  750,  1000,
                                                            1500, 2000, 3000, 5000, 7500, 10000};

bool development_column(std::size_t column) noexcept {
    return column == kOwnDevelopmentColumn || column == kRivalDevelopmentColumn;
}

/// The threshold of a column, whether it is on or not.
std::uint32_t attitude_value(const EditorPlayer& p, std::size_t column) noexcept {
    switch (column) {
        case kOwnDevelopmentColumn:
            return p.own_development;
        case kRivalDevelopmentColumn:
            return p.rival_development;
        case kOwnSizeColumn:
            return p.own_inhabitants;
        default:
            return p.rival_inhabitants;
    }
}

/// A development as the page shows it: the class, and how far into it ("Citizens +50 %").
std::string development_text(std::uint32_t development) {
    const std::uint32_t level = std::min<std::uint32_t>(development / 32, 4);
    const std::string name = ui::tr("editor.attitude.class" + std::to_string(level));
    const std::uint32_t share = development - level * 32;
    return share == 0 ? name : ui::tr("editor.attitude.class_share", {name, std::to_string(share * 100 / 32)});
}

/// A player's team as the page "Diplomacy" shows it.
std::string team_text(const EditorPlayer& p) {
    return p.team == 0 ? ui::tr("setup.match.no_team") : std::to_string(p.team);
}

/// The value a cell of the page "Attitude" shows; `enabled` false for a human, whose attitude
/// nothing reads; `brief` in the table, whose narrow columns of inhabitants name them in their heads.
std::string attitude_text(const EditorPlayer& p, std::size_t column, bool& enabled, bool brief = false) {
    enabled = !p.human;
    if (!enabled) {
        return ui::tr("editor.players.human");
    }
    if (column == kFirstIslandColumn) {
        switch (static_cast<sim::FirstIsland>(p.first_island)) {
            case sim::FirstIsland::Original:
                return ui::tr("editor.attitude.first_original");
            case sim::FirstIsland::AtRandom:
                return ui::tr("editor.attitude.first_random");
            case sim::FirstIsland::LargeAtRandom:
                return ui::tr("editor.attitude.first_large");
            default:
                return p.first_island_index < 0
                           ? ui::tr("editor.attitude.first_gone")
                           : ui::tr("editor.attitude.first_fixed", {count(std::size_t(p.first_island_index) + 1)});
        }
    }
    if (column == kStrengthColumn) {
        return p.level_name;
    }
    if ((p.attitude_flags & kAttitudeFlag[column]) == 0) {
        return ui::tr("editor.attitude.off");
    }
    const std::uint32_t v = attitude_value(p, column);
    if (development_column(column)) {
        return development_text(v);
    }
    return brief ? std::to_string(v) : ui::tr("editor.attitude.people", {std::to_string(v)});
}

constexpr std::array<std::uint32_t, 8> kGoodwillSteps = {0, 50, 100, 200, 500, 1000, 2000, 5000};

std::uint32_t step_goodwill(std::uint32_t value, bool forward) noexcept {
    if (forward) {
        for (const std::uint32_t g : kGoodwillSteps) {
            if (g > value) {
                return g;
            }
        }
        return kGoodwillSteps.front();
    }
    for (auto it = kGoodwillSteps.rbegin(); it != kGoodwillSteps.rend(); ++it) {
        if (*it < value) {
            return *it;
        }
    }
    return kGoodwillSteps.back();
}

/// The text of a value of the page "Others"; `enabled` whether a click changes it.
std::string neutral_text(const EditorModel& model, const EditorPlayer& p, std::size_t column, bool& enabled) {
    const EditorPlayer::Towards t = towards(model, p, party_of(column));
    enabled = true;
    switch (column) {
        case kNativesStanding:
            return ui::tr(!t.peace  ? "editor.relations.war"
                          : t.trade ? "editor.relations.trade_short"
                                    : "editor.relations.peace");
        case kNativesGoodwill:
            enabled = model.native_villages;
            return enabled ? count(t.goodwill) : std::string("-");
        case kPiratesStanding:
            return ui::tr(!t.peace    ? "editor.relations.war"
                          : t.lasting ? "editor.neutrals.lasting"
                                      : "editor.relations.peace");
        default:
            return ui::tr(t.trade ? "editor.relations.trade_yes" : "editor.relations.trade_no");
    }
}

}  // namespace

std::optional<std::int32_t> typed_money(std::string_view text) {
    const bool debt = !text.empty() && text.front() == '-';
    const std::string_view digits = debt ? text.substr(1) : text;
    if (digits.empty() || digits.size() > 8 ||
        !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    std::int64_t v = 0;
    for (const char c : digits) {
        v = v * 10 + (c - '0');
    }
    v = debt ? -v : v;
    if (v < kMinMoney || v > kMaxMoney) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(v);
}

void EditorPanel::layout_players(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.players.title"), Align::Left, Tone::Heading);
    y += 28;
    const std::size_t n = model.player_slots.size();
    const EditorPlayer* p = n > 0 ? &model.player_slots[std::min(m_player, n - 1)] : nullptr;
    const bool on = p != nullptr;
    const Tone tone = on ? Tone::Normal : Tone::Dim;
    const std::int32_t half = (m_w - kGap) / 2;
    const std::int32_t right = m_x + half + kGap;
    const std::int32_t rest = m_w - half - kGap;
    f.label(Rect{m_x, y, m_w, 18},
            on ? ui::tr("editor.players.slot", {count(std::min(m_player, n - 1) + 1), count(n)})
               : ui::tr("editor.players.slot", {"-", "-"}),
            Align::Left, tone);
    y += 18;
    f.cycle_button(kPlayerSlot, Rect{m_x, y, m_w, kButtonH}, on ? p->name : ui::tr("editor.objects.no_owner"), on);
    y += kButtonH + 2;
    // Two values side by side: a label over each half and its button below.
    const auto pair = [&](const char* left_label, Id left, std::string left_text, const char* right_label, Id right_id,
                          std::string right_text) {
        f.label(Rect{m_x, y, half, 18}, ui::tr(left_label), Align::Left, tone);
        f.label(Rect{right, y, rest, 18}, ui::tr(right_label), Align::Left, tone);
        y += 18;
        f.cycle_button(left, Rect{m_x, y, half, kButtonH}, std::move(left_text), on);
        f.cycle_button(right_id, Rect{right, y, rest, kButtonH}, std::move(right_text), on);
        y += kButtonH + 2;
    };
    pair("editor.players.role", kPlayerRole,
         ui::tr(on && p->human ? "editor.players.human" : "editor.players.computer"), "editor.players.colour",
         kPlayerColour, on ? p->colour : std::string("-"));
    f.label(Rect{m_x, y, m_w, 18}, ui::tr(model.savegame ? "editor.players.money_now" : "editor.players.money"),
            Align::Left, tone);
    y += 18;
    f.cycle_button(kPlayerMoney, Rect{m_x, y, half, kButtonH},
                   on ? ui::tr("editor.players.money_value", {std::to_string(p->money)}) : std::string("-"), on);
    f.button(kPlayerMoneyPage, Rect{right, y, rest, kButtonH}, ui::tr("editor.players.money_type"), on);
    y += kButtonH + 2;
    if (model.slot_factions.size() > 1) {
        // Packages' factions of the settlers' behaviour: only then is there a choice.
        f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.players.faction"), Align::Left, tone);
        y += 18;
        f.cycle_button(kPlayerFaction, Rect{m_x, y, m_w, kButtonH}, on ? p->faction_name : std::string("-"), on);
        y += kButtonH + 2;
    }
    pair("editor.players.monuments", kPlayerMonuments, on ? count(p->monuments_allowed) : "-", "editor.players.arches",
         kPlayerArches, on ? count(p->arches_allowed) : "-");
    f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.players.unlock"), Align::Left, tone);
    y += 18;
    f.cycle_button(kPlayerUnlock, Rect{m_x, y, m_w, kButtonH}, on ? unlock_text(p->unlock_stage) : std::string("-"),
                   on);
    y += kButtonH + 2;
    y += kGap - 2;
    f.button(kPlayerNamePage, Rect{m_x, y, half, kButtonH}, ui::tr("editor.players.rename"), on);
    f.button(kRelationsPage, Rect{right, y, rest, kButtonH}, ui::tr("editor.players.relations"), n > 1);
    y += kButtonH + kGap;
    f.button(kNeutralsPage, Rect{m_x, y, half, kButtonH}, ui::tr("editor.players.neutrals_short"),
             on && !model.neutrals.empty());
    f.button(kAttitudePage, Rect{right, y, rest, kButtonH}, ui::tr("editor.players.attitude"), on);
    y += kButtonH + kGap;
    f.button(kPlayerAdd, Rect{m_x, y, half, kButtonH}, ui::tr("editor.players.add"), model.can_add_player);
    f.button(kPlayerRemove, Rect{right, y, rest, kButtonH}, ui::tr("editor.players.remove"), model.can_remove_player);
    y += kButtonH + kGap;
    note_and_back(model, y, "editor.players.note", "editor.players.note_short", kBack, "editor.back");
}

void EditorPanel::layout_player_name(const EditorModel& model) {
    if (model.player_slots.empty()) {
        m_page = Page::Players;
        layout_players(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.players.rename_title"), Align::Left, Tone::Heading);
    y += 34;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.players.name"));
    y += kLine;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    f.paragraph(Rect{m_x, y, m_w, 2 * 20}, ui::tr("editor.players.name_note"), Tone::Dim, 20);
    y += 2 * 20 + 4;
    const bool valid = m_text.empty() || sim::valid_name(m_text, sim::CityOrder::kMaxNameLength);
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename_ok"), valid);
    f.button(kPlayersBack, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_player_money(const EditorModel& model) {
    if (model.player_slots.empty()) {
        m_page = Page::Players;
        layout_players(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    const EditorPlayer& p = model.player_slots[std::min(m_player, model.player_slots.size() - 1)];
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.players.money_title", {p.name}), Align::Left, Tone::Heading);
    y += 34;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr(model.savegame ? "editor.players.money_now" : "editor.players.money"));
    y += kLine;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    const std::optional<std::int32_t> money = typed_money(m_text);
    f.paragraph(Rect{m_x, y, m_w, 2 * 20},
                ui::tr("editor.players.money_note", {std::to_string(kMinMoney), std::to_string(kMaxMoney)}),
                money ? Tone::Dim : Tone::Warning, 20);
    y += 2 * 20 + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename_ok"), money.has_value());
    f.button(kPlayersBack, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_attitude(const EditorModel& model) {
    const std::size_t n = model.player_slots.size();
    if (n == 0) {
        m_page = Page::Players;
        layout_players(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.attitude.title"), Align::Left, Tone::Heading);
    y += 28;
    const EditorPlayer& p = model.player_slots[std::min(m_player, n - 1)];
    f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.relations.of"), Align::Left, Tone::Normal);
    y += 18;
    f.cycle_button(kPlayerSlot, Rect{m_x, y, m_w, kButtonH}, p.name);
    y += kButtonH + 2;
    for (std::size_t c = 0; c < kAttitudeColumns; ++c) {
        bool enabled = true;
        std::string text = attitude_text(p, c, enabled);
        f.label(Rect{m_x, y, m_w, 18}, ui::tr(kAttitudeHeads[c]), Align::Left, enabled ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(kAttitudeCell + static_cast<Id>(c), Rect{m_x, y, m_w, kButtonH}, std::move(text), enabled);
        y += kButtonH + 2;
    }
    y += kGap;
    note_and_back(model, y, "editor.attitude.note", "editor.attitude.note_short", kPlayersBack,
                  "editor.relations.back");
}

void EditorPanel::layout_attitude_table(const EditorModel& model) {
    const std::size_t n = model.player_slots.size();
    if (n == 0) {
        m_page = Page::Players;
        layout_players_table(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    dialog_tabs(model, "editor.attitude.title", Page::Attitude);
    y += kButtonH + kGap + 4;
    // The players down the left, as wide as the columns leave; a column for each threshold, the first
    // island and the strength, as wide as its values need, its head on up to three lines.
    constexpr std::array<std::int32_t, kAttitudeColumns> kWidths = {128, 128, 80, 80, 133, 156};
    constexpr std::int32_t kColumnGap = 4;
    std::array<std::int32_t, kAttitudeColumns + 1> xs{};
    xs.back() = m_x + m_w + kColumnGap;
    for (std::size_t i = kAttitudeColumns; i-- > 0;) {
        xs[i] = xs[i + 1] - kColumnGap - kWidths[i] * m_w / 930;
    }
    const std::int32_t names = xs.front() - m_x;
    for (std::size_t i = 0; i < kAttitudeColumns; ++i) {
        const Rect head{xs[i], y, xs[i + 1] - xs[i] - kColumnGap, 3 * 18};
        f.paragraph(head, ui::tr(kAttitudeHeads[i]), Tone::Dim, 18);
        offer_tip(head, ui::tr(std::string(kAttitudeHeads[i]) + ".tip"));
    }
    y += 3 * 18 + 2;
    constexpr std::int32_t kRow = kButtonH + 2;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t bottom = foot - 2 * 20 - kGap;
    m_page_rows = std::clamp<std::size_t>(static_cast<std::size_t>(std::max(1, (bottom - y) / kRow)), 1, kNeutralRows);
    m_first = std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const EditorPlayer& p = model.player_slots[m_first + row];
        f.label(Rect{m_x, y, 40, kButtonH}, count(m_first + row + 1), Align::Right, Tone::Dim);
        const Rect name{m_x + 40, y, names - 40 - kColumnGap, kButtonH};
        offer_tip(name, p.name);  // a long one is wider than its room
        f.label(name, p.name, Align::Left, Tone::Normal);
        for (std::size_t i = 0; i < kAttitudeColumns; ++i) {
            bool enabled = true;
            std::string text = attitude_text(p, i, enabled, true);
            const Rect cell{xs[i], y, xs[i + 1] - xs[i] - kColumnGap, kButtonH};
            const Id id = kAttitudeTable + static_cast<Id>(row * kAttitudeColumns + i);
            if (development_column(i) && enabled) {
                offer_tip(cell, text);  // "Aristocrats +50 %" is wider than its cell
            }
            f.cycle_button(id, cell, std::move(text), enabled);
            if (i == kFirstIslandColumn) {
                offer_tip(cell, ui::tr("editor.attitude.first_island.tip"));
            }
        }
        y += kRow;
    }
    const bool notice = !model.notice.empty();
    f.paragraph(Rect{m_x, bottom, m_w, 2 * 20}, notice ? model.notice : ui::tr("editor.attitude.note"),
                notice && model.notice_is_error ? Tone::Warning : Tone::Dim, 20,
                notice ? std::string() : ui::tr("editor.attitude.note_short"));
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    if (n > m_page_rows) {
        const std::int32_t eighth = (quarter - kGap) / 2;
        f.button(kPrevious, Rect{m_x, foot, eighth, kButtonH}, "<", m_first > 0);
        f.button(kNext, Rect{m_x + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">",
                 m_first + m_page_rows < n);
    }
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

std::optional<EditorRequest> EditorPanel::press_attitude(const EditorModel& model, std::size_t slot, std::size_t column,
                                                         bool forward) const {
    if (slot >= model.player_slots.size() || column >= kAttitudeColumns || model.player_slots[slot].human) {
        return std::nullopt;
    }
    EditorRequest r{EditorRequest::Kind::SetPlayer};
    r.player = model.player_slots[slot];
    r.name = r.player.own_name;
    r.index = 5;  // the attitude
    EditorPlayer& p = r.player;
    if (column == kFirstIslandColumn) {
        // As the original, at random, large at random, then each island of the map, round (the
        // right button back).
        r.index = 8;
        constexpr std::size_t kChoices = 3;
        const std::size_t positions = model.islands + kChoices;
        std::size_t at = 0;
        if (p.first_island == static_cast<std::uint8_t>(sim::FirstIsland::AtRandom)) {
            at = 1;
        } else if (p.first_island == static_cast<std::uint8_t>(sim::FirstIsland::LargeAtRandom)) {
            at = 2;
        } else if (p.first_island == static_cast<std::uint8_t>(sim::FirstIsland::Fixed)) {
            at = p.first_island_index < 0 ? (forward ? kChoices - 1 : kChoices)
                                          : static_cast<std::size_t>(p.first_island_index) + kChoices;
        }
        const std::size_t next = step(at, positions, forward);
        p.first_island = static_cast<std::uint8_t>(next == 0   ? sim::FirstIsland::Original
                                                   : next == 1 ? sim::FirstIsland::AtRandom
                                                   : next == 2 ? sim::FirstIsland::LargeAtRandom
                                                               : sim::FirstIsland::Fixed);
        p.first_island_index = next >= kChoices ? static_cast<std::int32_t>(next - kChoices) : -1;
        return r;
    }
    if (column == kStrengthColumn) {
        r.index = 9;
        p.ai_level = static_cast<std::uint8_t>(step(p.ai_level, std::size_t{sim::Player::kAiLevels} + 1, forward));
        return r;
    }
    // Off, then the steps, round (the right button back). A threshold between two steps goes on
    // to the next one or back to the one before.
    const bool on = (p.attitude_flags & kAttitudeFlag[column]) != 0;
    const std::uint32_t value = attitude_value(p, column);
    const std::size_t steps = development_column(column) ? kDevelopmentSteps.size() : kInhabitantSteps.size();
    const auto step_value = [&](std::size_t i) -> std::uint32_t {
        return development_column(column) ? kDevelopmentSteps[i] : kInhabitantSteps[i];
    };
    // The position: 0 off, i + 1 the step i.
    std::size_t next = forward ? 1 : steps;
    if (on) {
        std::optional<std::size_t> exact;
        for (std::size_t i = 0; i < steps; ++i) {
            if (step_value(i) == value) {
                exact = i;
            }
        }
        if (exact) {
            next = step(*exact + 1, steps + 1, forward);
        } else {
            next = 0;
            for (std::size_t i = 0; i < steps; ++i) {
                if (forward && step_value(i) > value) {
                    next = i + 1;
                    break;
                }
                if (!forward && step_value(i) < value) {
                    next = i + 1;
                }
            }
        }
    }
    if (next == 0) {
        p.attitude_flags &= ~kAttitudeFlag[column];
    } else {
        p.attitude_flags |= kAttitudeFlag[column];
        const std::uint32_t v = step_value(next - 1);
        switch (column) {
            case kOwnDevelopmentColumn:
                p.own_development = static_cast<std::uint8_t>(v);
                break;
            case kRivalDevelopmentColumn:
                p.rival_development = static_cast<std::uint8_t>(v);
                break;
            case kOwnSizeColumn:
                p.own_inhabitants = static_cast<std::uint16_t>(v);
                break;
            default:
                p.rival_inhabitants = static_cast<std::uint16_t>(v);
                break;
        }
    }
    return r;
}

std::optional<EditorRequest> EditorPanel::press_team(const EditorModel& model, std::size_t slot, bool forward) {
    if (slot >= model.player_slots.size()) {
        return std::nullopt;
    }
    EditorRequest r{EditorRequest::Kind::SetPlayer};
    r.player = model.player_slots[slot];
    r.name = r.player.own_name;
    r.index = 10;  // the team
    r.player.team = static_cast<std::uint8_t>(
        step(r.player.team, std::min(model.player_slots.size(), sim::kMaxPlayers) + 1, forward));
    return r;
}

void EditorPanel::layout_relations(const EditorModel& model) {
    const std::size_t n = model.player_slots.size();
    if (n < 2) {
        m_page = Page::Players;
        layout_players(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.relations.title"), Align::Left, Tone::Heading);
    y += 28;
    const std::size_t a = std::min(m_player, n - 1);
    if (m_partner >= n || m_partner == a) {
        m_partner = (a + 1) % n;
    }
    const EditorPlayer& p = model.player_slots[a];
    const EditorPlayer& q = model.player_slots[m_partner];
    const EditorPlayer::Standing s = m_partner < p.relations.size() ? p.relations[m_partner] : EditorPlayer::Standing{};
    f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.relations.of"), Align::Left, Tone::Normal);
    y += 18;
    f.label(Rect{m_x, y, m_w, kButtonH}, p.name, Align::Left, Tone::Normal);
    y += kButtonH + 2;
    const auto value = [&](Id id, const std::string& label, std::string text, bool enabled) {
        f.label(Rect{m_x, y, m_w, 18}, label, Align::Left, enabled ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(id, Rect{m_x, y, m_w, kButtonH}, std::move(text), enabled);
        y += kButtonH + 2;
    };
    value(kPlayerTeam, ui::tr("setup.match.team"), team_text(p), true);
    value(kRelationPartner, ui::tr("editor.relations.with"), q.name, true);
    value(kRelationPeace, ui::tr("editor.relations.standing"),
          ui::tr(s.peace ? "editor.relations.peace" : "editor.relations.war"), !s.fixed);
    value(kRelationTrade, ui::tr("editor.relations.trade"),
          ui::tr(s.trade ? "editor.relations.trade_yes" : "editor.relations.trade_no"), s.peace && !s.fixed);
    value(kRelationAlliance, ui::tr("editor.relations.alliance"),
          ui::tr(s.alliance ? "editor.relations.trade_yes" : "editor.relations.trade_no"), s.peace && !s.fixed);
    y += kGap;
    note_and_back(model, y, "editor.relations.note", "editor.relations.note", kPlayersBack, "editor.relations.back");
}

void EditorPanel::layout_players_table(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    const std::size_t n = model.player_slots.size();
    dialog_tabs(model, "editor.players.title", Page::Players);
    y += kButtonH + kGap + 4;
    // Every slot in a row: its number, then a button for each of its values.
    constexpr std::int32_t kNumber = 38;
    // Each column as wide as its values and its head need, the name what they leave; with packages'
    // factions to choose, a column of them takes room from the name.
    const bool factions = model.slot_factions.size() > 1;
    constexpr std::array<std::int32_t, 8> kWidths = {0, 102, 98, 123, 116, 77, 128, 100};
    constexpr std::array<const char*, 8> kHeads = {
        "editor.players.name",      "editor.players.role",   "editor.players.colour",       "editor.players.money",
        "editor.players.monuments", "editor.players.arches", "editor.players.unlock_short", "editor.players.faction"};
    const std::size_t columns = factions ? 8 : 7;
    constexpr std::int32_t kColumnGap = 2;
    std::array<std::int32_t, 9> x{};
    x[columns] = m_x + m_w + kColumnGap;
    for (std::size_t c = columns; c-- > 1;) {
        x[c] = x[c + 1] - kColumnGap - kWidths[c] * m_w / 930;
    }
    x[0] = m_x + kNumber;
    for (std::size_t c = 0; c < columns; ++c) {
        // A saved game's players have their money now, not the money they start with.
        const char* head = c == 3 && model.savegame ? "editor.players.money_now" : kHeads[c];
        f.paragraph(Rect{x[c], y, x[c + 1] - x[c] - kColumnGap, 2 * 18}, ui::tr(head), Tone::Dim, 18);
    }
    y += 2 * 18 + 2;
    // As many rows as fit above the note and the foot's buttons; the others on pages.
    constexpr std::int32_t kRow = kButtonH + 2;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t bottom = foot - 2 * 20 - kGap;
    m_page_rows = std::clamp<std::size_t>(static_cast<std::size_t>(std::max(1, (bottom - y) / kRow)), 1, kTableRows);
    m_first = n == 0 ? 0 : std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const std::size_t i = m_first + row;
        const EditorPlayer& p = model.player_slots[i];
        const Id base = kPlayerTable + static_cast<Id>(row) * 8;
        const auto cell = [&](std::size_t c) { return Rect{x[c], y, x[c + 1] - x[c] - kColumnGap, kButtonH}; };
        f.label(Rect{m_x, y, kNumber, kButtonH}, count(i + 1), Align::Right, Tone::Dim);
        offer_tip(cell(0), p.name);  // a long one is wider than its cell
        f.button(base, cell(0), p.name, true, i == m_player);
        f.cycle_button(base + 1, cell(1), ui::tr(p.human ? "editor.players.human" : "editor.players.computer"));
        f.cycle_button(base + 2, cell(2), p.colour);
        // The money: a click steps it, the button beside it types it.
        const Rect money = cell(3);
        constexpr std::int32_t kType = 28;
        f.cycle_button(base + 3, Rect{money.x, money.y, money.w - kType - 2, money.h}, std::to_string(p.money));
        f.button(base + 7, Rect{money.x + money.w - kType, money.y, kType, money.h}, "...");
        f.cycle_button(base + 4, cell(4), count(p.monuments_allowed));
        f.cycle_button(base + 5, cell(5), count(p.arches_allowed));
        f.cycle_button(kPlayerUnlockTable + static_cast<Id>(row), cell(6), unlock_text(p.unlock_stage));
        if (factions) {
            offer_tip(cell(7), p.faction_name);  // a package names it, as long as it likes
            f.cycle_button(base + 6, cell(7), p.faction_name);
        }
        y += kRow;
    }
    // The notice or the note, then adding, taking away, the pages and the way back.
    const bool notice = !model.notice.empty();
    f.paragraph(Rect{m_x, bottom, m_w, 2 * 20}, notice ? model.notice : ui::tr("editor.players.table_note"),
                notice && model.notice_is_error ? Tone::Warning : Tone::Dim, 20,
                notice ? std::string() : ui::tr("editor.players.note_short"));
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    f.button(kPlayerAdd, Rect{m_x, foot, quarter, kButtonH}, ui::tr("editor.players.add"), model.can_add_player);
    f.button(kPlayerRemove, Rect{m_x + quarter + kGap, foot, quarter, kButtonH}, ui::tr("editor.players.remove"),
             model.can_remove_player);
    if (n > m_page_rows) {
        const std::int32_t eighth = (quarter - kGap) / 2;
        const std::int32_t px = m_x + 2 * (quarter + kGap);
        f.button(kPrevious, Rect{px, foot, eighth, kButtonH}, "<", m_first > 0);
        f.button(kNext, Rect{px + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">",
                 m_first + m_page_rows < n);
    }
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

void EditorPanel::dialog_tabs(const EditorModel& model, const char* heading, Page page) {
    // The heading, and the dialog's tabs at its right.
    ui::Form& f = m_form;
    const std::int32_t y = m_top + 6;
    constexpr std::int32_t kTab = 150;
    const std::size_t n = model.player_slots.size();
    f.label(Rect{m_x, y, m_w - 4 * (kTab + kGap), 28}, ui::tr(heading), Align::Left, Tone::Heading);
    f.tab(kTabPlayers, Rect{m_x + m_w - 4 * kTab - 3 * kGap, y, kTab, kButtonH}, ui::tr("editor.players.tab_players"),
          page == Page::Players);
    f.tab(kTabRelations, Rect{m_x + m_w - 3 * kTab - 2 * kGap, y, kTab, kButtonH},
          ui::tr("editor.players.tab_relations"), page == Page::Relations, n > 1);
    f.tab(kTabNeutrals, Rect{m_x + m_w - 2 * kTab - kGap, y, kTab, kButtonH}, ui::tr("editor.players.tab_neutrals"),
          page == Page::Neutrals, n > 0 && !model.neutrals.empty());
    f.tab(kTabAttitude, Rect{m_x + m_w - kTab, y, kTab, kButtonH}, ui::tr("editor.players.tab_attitude"),
          page == Page::Attitude, n > 0);
}

void EditorPanel::layout_neutrals(const EditorModel& model) {
    const std::size_t n = model.player_slots.size();
    if (n == 0 || model.neutrals.empty()) {
        m_page = Page::Players;
        layout_players(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.neutrals.title"), Align::Left, Tone::Heading);
    y += 28;
    const EditorPlayer& p = model.player_slots[std::min(m_player, n - 1)];
    f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.relations.of"), Align::Left, Tone::Normal);
    y += 18;
    f.cycle_button(kPlayerSlot, Rect{m_x, y, m_w, kButtonH}, p.name);
    y += kButtonH + 2;
    for (const std::size_t c : neutral_columns(model)) {
        bool enabled = true;
        std::string text = neutral_text(model, p, c, enabled);
        f.label(Rect{m_x, y, m_w, 18}, ui::tr(kNeutralHeads[c]), Align::Left, enabled ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(kNeutralCell + static_cast<Id>(c), Rect{m_x, y, m_w, kButtonH}, std::move(text), enabled);
        y += kButtonH + 2;
    }
    y += kGap;
    note_and_back(model, y, "editor.neutrals.note", "editor.neutrals.note_short", kPlayersBack,
                  "editor.relations.back");
}

void EditorPanel::layout_neutrals_table(const EditorModel& model) {
    const std::size_t n = model.player_slots.size();
    if (n == 0 || model.neutrals.empty()) {
        m_page = Page::Players;
        layout_players_table(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    dialog_tabs(model, "editor.neutrals.title", Page::Neutrals);
    y += kButtonH + kGap + 4;
    // The players down the left; a column for each value towards a party the world has.
    constexpr std::int32_t kNames = 220;
    const std::vector<std::size_t> columns = neutral_columns(model);
    const auto shown = static_cast<std::int32_t>(columns.size());
    const std::int32_t cell = std::min<std::int32_t>(170, (m_w - kNames) / shown - kGap);
    const auto column_x = [&](std::size_t i) { return m_x + kNames + static_cast<std::int32_t>(i) * (cell + kGap); };
    for (std::size_t i = 0; i < columns.size(); ++i) {
        f.label(Rect{column_x(i), y, cell, 18}, ui::tr(kNeutralHeads[columns[i]]), Align::Centre, Tone::Dim);
    }
    y += 20;
    constexpr std::int32_t kRow = kButtonH + 2;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t bottom = foot - 2 * 20 - kGap;
    m_page_rows = std::clamp<std::size_t>(static_cast<std::size_t>(std::max(1, (bottom - y) / kRow)), 1, kNeutralRows);
    m_first = std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const EditorPlayer& p = model.player_slots[m_first + row];
        f.label(Rect{m_x, y, 40, kButtonH}, count(m_first + row + 1), Align::Right, Tone::Dim);
        f.label(Rect{m_x + 42, y, kNames - 42 - kGap, kButtonH}, p.name, Align::Left, Tone::Normal);
        for (std::size_t i = 0; i < columns.size(); ++i) {
            bool enabled = true;
            std::string text = neutral_text(model, p, columns[i], enabled);
            const Id id = kNeutralTable + static_cast<Id>(row * kNeutralColumns + columns[i]);
            f.cycle_button(id, Rect{column_x(i), y, cell, kButtonH}, std::move(text), enabled);
        }
        y += kRow;
    }
    const bool notice = !model.notice.empty();
    f.paragraph(Rect{m_x, bottom, m_w, 2 * 20}, notice ? model.notice : ui::tr("editor.neutrals.table_note"),
                notice && model.notice_is_error ? Tone::Warning : Tone::Dim, 20,
                notice ? std::string() : ui::tr("editor.neutrals.note_short"));
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    if (n > m_page_rows) {
        const std::int32_t eighth = (quarter - kGap) / 2;
        f.button(kPrevious, Rect{m_x, foot, eighth, kButtonH}, "<", m_first > 0);
        f.button(kNext, Rect{m_x + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">",
                 m_first + m_page_rows < n);
    }
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

std::optional<EditorRequest> EditorPanel::press_neutral(const EditorModel& model, std::size_t slot, std::size_t column,
                                                        bool forward) const {
    if (slot >= model.player_slots.size() || column >= kNeutralColumns) {
        return std::nullopt;
    }
    const EditorNeutral party = party_of(column);
    if (!neutral_index(model, party)) {
        return std::nullopt;
    }
    const EditorPlayer& p = model.player_slots[slot];
    EditorPlayer::Towards t = towards(model, p, party);
    switch (column) {
        case kNativesStanding: {
            // War, peace, peace and trade, round (the right button back): the natives trade at peace.
            const std::size_t next = step(!t.peace ? 0 : t.trade ? 2 : 1, 3, forward);
            t.peace = next > 0;
            t.trade = next == 2;
            break;
        }
        case kNativesGoodwill:
            if (!model.native_villages) {
                return std::nullopt;
            }
            t.goodwill = step_goodwill(t.goodwill, forward);
            break;
        case kPiratesStanding: {
            // War, peace (it fades as a bought one), lasting peace, round.
            const std::size_t next = step(!t.peace ? 0 : t.lasting ? 2 : 1, 3, forward);
            t.peace = next > 0;
            t.lasting = next == 2;
            break;
        }
        default:
            t.trade = !t.trade;
            break;
    }
    EditorRequest r{EditorRequest::Kind::SetNeutral};
    r.player.slot = p.slot;
    r.player.towards = {t};
    r.index = static_cast<std::size_t>(party);
    return r;
}

void EditorPanel::layout_relations_table(const EditorModel& model) {
    const std::size_t n = model.player_slots.size();
    if (n < 2) {
        m_page = Page::Players;
        layout_players_table(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    dialog_tabs(model, "editor.relations.title", Page::Relations);
    y += kButtonH + kGap + 4;
    // The players down the left with their teams, and along the top by their numbers; each cell how
    // the two stand.
    constexpr std::int32_t kTeam = 84;
    constexpr std::int32_t kTeamX = 220;
    constexpr std::int32_t kNames = kTeamX + kTeam + kGap;
    constexpr std::int32_t kCell = 84;  // room for the longest standing in the smaller screens' font
    const auto columns = static_cast<std::size_t>(std::max<std::int32_t>(1, (m_w - kNames) / (kCell + 2)));
    const std::size_t shown = std::min({n, columns, kTableSide});
    m_first_column = n <= shown ? 0 : std::min(m_first_column, n - shown);
    const std::int32_t cell = std::min<std::int32_t>(110, (m_w - kNames) / static_cast<std::int32_t>(shown) - 2);
    f.label(Rect{m_x + kTeamX, y, kTeam, 18}, ui::tr("setup.match.team"), Align::Centre, Tone::Dim);
    offer_tip(Rect{m_x + kTeamX, y, kTeam, 18}, ui::tr("editor.relations.team.tip"));
    for (std::size_t c = 0; c < shown; ++c) {
        const std::size_t b = m_first_column + c;
        f.label(Rect{m_x + kNames + static_cast<std::int32_t>(c) * (cell + 2), y, cell, 18}, count(b + 1),
                Align::Centre, Tone::Dim);
    }
    y += 20;
    constexpr std::int32_t kRow = kButtonH + 2;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t bottom = foot - 2 * 20 - kGap;
    m_page_rows = std::clamp<std::size_t>(static_cast<std::size_t>(std::max(1, (bottom - y) / kRow)), 1, kTableSide);
    m_first = std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const std::size_t a = m_first + row;
        const EditorPlayer& p = model.player_slots[a];
        // The number, and the player's own name or else its colour (the colour's name is shorter).
        f.label(Rect{m_x, y, 40, kButtonH}, count(a + 1), Align::Right, Tone::Dim);
        f.label(Rect{m_x + 42, y, kTeamX - 42 - kGap, kButtonH}, p.name, Align::Left, Tone::Normal);
        f.cycle_button(kTeamTable + static_cast<Id>(row), Rect{m_x + kTeamX, y, kTeam, kButtonH}, team_text(p));
        for (std::size_t c = 0; c < shown; ++c) {
            const std::size_t b = m_first_column + c;
            const Rect r{m_x + kNames + static_cast<std::int32_t>(c) * (cell + 2), y, cell, kButtonH};
            if (a == b) {
                f.label(r, "-", Align::Centre, Tone::Dim);
                continue;
            }
            const EditorPlayer::Standing s = b < p.relations.size() ? p.relations[b] : EditorPlayer::Standing{};
            const char* text = !s.peace     ? "editor.relations.war"
                               : s.alliance ? "editor.relations.alliance"
                               : s.trade    ? "editor.relations.trade_short"
                                            : "editor.relations.peace";
            f.cycle_button(kRelationTable + static_cast<Id>(row * kTableSide + c), r, ui::tr(text), !s.fixed);
        }
        y += kRow;
    }
    const bool notice = !model.notice.empty();
    f.paragraph(Rect{m_x, bottom, m_w, 2 * 20}, notice ? model.notice : ui::tr("editor.relations.table_note"),
                notice && model.notice_is_error ? Tone::Warning : Tone::Dim, 20,
                notice ? std::string() : ui::tr("editor.relations.note"));
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    if (n > m_page_rows) {
        const std::int32_t eighth = (quarter - kGap) / 2;
        f.button(kPrevious, Rect{m_x, foot, eighth, kButtonH}, "<", m_first > 0);
        f.button(kNext, Rect{m_x + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">",
                 m_first + m_page_rows < n);
    }
    if (n > shown) {
        const std::int32_t eighth = (quarter - kGap) / 2;
        const std::int32_t px = m_x + quarter + kGap;
        f.button(kColumnsBack, Rect{px, foot, eighth, kButtonH}, "<<", m_first_column > 0);
        f.button(kColumnsOn, Rect{px + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">>",
                 m_first_column + shown < n);
    }
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

std::optional<EditorRequest> EditorPanel::press_players(Id id, const EditorModel& model, bool forward, bool& known) {
    switch (id) {
        case kPlayersPage:
        case kTabPlayers:
            m_page = Page::Players;
            m_first = 0;
            return std::nullopt;
        case kTabRelations:
            if (model.player_slots.size() > 1) {
                m_page = Page::Relations;
                m_first = 0;
                m_first_column = 0;
            }
            return std::nullopt;
        case kTabNeutrals:
        case kNeutralsPage:
            if (!model.player_slots.empty() && !model.neutrals.empty()) {
                m_page = Page::Neutrals;
                m_first = 0;
            }
            return std::nullopt;
        case kColumnsBack:
            m_first_column = m_first_column > kTableSide / 2 ? m_first_column - kTableSide / 2 : 0;
            return std::nullopt;
        case kColumnsOn:
            m_first_column += kTableSide / 2;
            return std::nullopt;
        case kPlayerSlot:
            if (!model.player_slots.empty()) {
                m_player = step(std::min(m_player, model.player_slots.size() - 1), model.player_slots.size(), forward);
            }
            return std::nullopt;
        case kPlayerNamePage:
            if (!model.player_slots.empty()) {
                m_page = Page::PlayerName;
                m_text = model.player_slots[std::min(m_player, model.player_slots.size() - 1)].own_name;
                m_form.set_focus(kField);
                m_form.select_all();
            }
            return std::nullopt;
        case kPlayerMoneyPage:
            if (!model.player_slots.empty()) {
                m_page = Page::PlayerMoney;
                m_text = std::to_string(model.player_slots[std::min(m_player, model.player_slots.size() - 1)].money);
                m_form.set_focus(kField);
                m_form.select_all();
            }
            return std::nullopt;
        case kTabAttitude:
        case kAttitudePage:
            if (!model.player_slots.empty()) {
                m_page = Page::Attitude;
                m_first = 0;
            }
            return std::nullopt;
        case kRelationsPage:
            if (model.player_slots.size() > 1) {
                m_page = Page::Relations;
            }
            return std::nullopt;
        case kRelationPartner: {
            const std::size_t n = model.player_slots.size();
            if (n > 1) {
                // The others only: the slot itself is skipped.
                const std::size_t a = std::min(m_player, n - 1);
                do {
                    m_partner = step(std::min(m_partner, n - 1), n, forward);
                } while (m_partner == a);
            }
            return std::nullopt;
        }
        case kRelationPeace:
        case kRelationTrade:
        case kRelationAlliance: {
            const std::size_t n = model.player_slots.size();
            if (n < 2 || m_partner >= n) {
                return std::nullopt;
            }
            const EditorPlayer& p = model.player_slots[std::min(m_player, n - 1)];
            EditorPlayer::Standing s =
                m_partner < p.relations.size() ? p.relations[m_partner] : EditorPlayer::Standing{};
            if (id == kRelationPeace) {
                s.peace = !s.peace;
                s.trade = s.trade && s.peace;  // war ends trade and an alliance
                s.alliance = s.alliance && s.peace;
            } else if (id == kRelationAlliance) {
                s.alliance = !s.alliance && s.peace;
            } else {
                s.trade = !s.trade && s.peace;
            }
            EditorRequest r{EditorRequest::Kind::SetRelations};
            r.player.slot = p.slot;
            r.player.relations = {s};
            r.index = model.player_slots[m_partner].slot;
            return r;
        }
        case kPlayerTeam:
            return press_team(model, std::min(m_player, model.player_slots.size()), forward);
        case kPlayersBack:
            m_page = Page::Players;
            m_form.set_focus(std::nullopt);
            return std::nullopt;
        case kPlayerAdd:
            m_player = model.player_slots.size();  // the new one
            return EditorRequest{EditorRequest::Kind::AddPlayer};
        case kPlayerRemove:
            // The slot shown stays; once the last is gone, the page shows the one before (it
            // clamps the choice), and a refused removal leaves it as it was.
            return EditorRequest{EditorRequest::Kind::RemovePlayer};
        case kPlayerRole:
        case kPlayerColour:
        case kPlayerMoney:
        case kPlayerMonuments:
        case kPlayerArches:
        case kPlayerUnlock:
        case kPlayerFaction: {
            if (model.player_slots.empty()) {
                return std::nullopt;
            }
            EditorRequest r{EditorRequest::Kind::SetPlayer};
            r.player = model.player_slots[std::min(m_player, model.player_slots.size() - 1)];
            r.name = r.player.own_name;
            EditorPlayer& p = r.player;
            if (id == kPlayerRole) {
                p.human = !p.human;
            } else if (id == kPlayerColour) {
                r.index = forward ? 1 : 2;  // the viewer steps the banner among the free ones
            } else if (id == kPlayerMoney) {
                // 1000 a click, 10 000 above 50 000.
                const std::int32_t stepped = p.money >= 50'000 || (!forward && p.money > 50'000) ? 10'000 : 1'000;
                p.money = forward ? p.money + stepped : p.money - stepped;
            } else if (id == kPlayerFaction) {
                // The next faction of the choice, or the one before.
                const auto& all = model.slot_factions;
                if (all.size() < 2) {
                    return std::nullopt;
                }
                const auto it = std::find(all.begin(), all.end(), p.faction);
                const std::size_t at = it == all.end() ? 0 : static_cast<std::size_t>(it - all.begin());
                p.faction = all[step(at, all.size(), forward)];
                r.index = 4;
            } else if (id == kPlayerUnlock) {
                // The stages in turn; its own choice is left on the first click.
                p.unlock_stage = static_cast<std::int8_t>(
                    p.unlock_stage < 0 ? (forward ? 0 : kUnlockStages - 1)
                                       : step(static_cast<std::size_t>(p.unlock_stage), kUnlockStages, forward));
                r.index = 7;
            } else if (id == kPlayerMonuments) {
                p.monuments_allowed = static_cast<std::uint16_t>(step(p.monuments_allowed, 10, forward));
            } else {
                p.arches_allowed = static_cast<std::uint16_t>(step(p.arches_allowed, 10, forward));
            }
            return r;
        }
        default:
            break;
    }
    if (id >= kPlayerTable && id < kPlayerTable + static_cast<Id>(8 * kTableRows)) {
        // A cell of the players' table: its row's slot, then what its button on the column's
        // page does.
        const auto row = static_cast<std::size_t>((id - kPlayerTable) / 8);
        const auto column = (id - kPlayerTable) % 8;
        if (m_first + row >= model.player_slots.size()) {
            return std::nullopt;
        }
        m_player = m_first + row;
        constexpr std::array<Id, 8> kCells = {kPlayerNamePage,  kPlayerRole,   kPlayerColour,  kPlayerMoney,
                                              kPlayerMonuments, kPlayerArches, kPlayerFaction, kPlayerMoneyPage};
        return press(kCells[static_cast<std::size_t>(column)], model, forward);
    }
    if (id >= kPlayerUnlockTable && id < kPlayerUnlockTable + static_cast<Id>(kTableRows)) {
        const auto row = static_cast<std::size_t>(id - kPlayerUnlockTable);
        if (m_first + row >= model.player_slots.size()) {
            return std::nullopt;
        }
        m_player = m_first + row;
        return press(kPlayerUnlock, model, forward);
    }
    if (id >= kAttitudeTable && id < kAttitudeTable + static_cast<Id>(kNeutralRows * kAttitudeColumns)) {
        const auto cell = static_cast<std::size_t>(id - kAttitudeTable);
        return press_attitude(model, m_first + cell / kAttitudeColumns, cell % kAttitudeColumns, forward);
    }
    if (id >= kAttitudeCell && id < kAttitudeCell + static_cast<Id>(kAttitudeColumns) && !model.player_slots.empty()) {
        return press_attitude(model, std::min(m_player, model.player_slots.size() - 1),
                              static_cast<std::size_t>(id - kAttitudeCell), forward);
    }
    if (id >= kNeutralTable && id < kNeutralTable + static_cast<Id>(kNeutralRows * kNeutralColumns)) {
        const auto cell = static_cast<std::size_t>(id - kNeutralTable);
        return press_neutral(model, m_first + cell / kNeutralColumns, cell % kNeutralColumns, forward);
    }
    if (id >= kNeutralCell && id < kNeutralCell + static_cast<Id>(kNeutralColumns) && !model.player_slots.empty()) {
        return press_neutral(model, std::min(m_player, model.player_slots.size() - 1),
                             static_cast<std::size_t>(id - kNeutralCell), forward);
    }
    if (id >= kTeamTable && id < kTeamTable + static_cast<Id>(kTableSide)) {
        return press_team(model, m_first + static_cast<std::size_t>(id - kTeamTable), forward);
    }
    if (id >= kRelationTable && id < kRelationTable + static_cast<Id>(kTableSide * kTableSide)) {
        // A cell of the diplomacy table: war, peace, peace and trade, an alliance with
        // trade, round (the right button back).
        const auto a = m_first + static_cast<std::size_t>(id - kRelationTable) / kTableSide;
        const auto b = m_first_column + static_cast<std::size_t>(id - kRelationTable) % kTableSide;
        const std::size_t n = model.player_slots.size();
        if (a >= n || b >= n || a == b) {
            return std::nullopt;
        }
        const EditorPlayer& p = model.player_slots[a];
        EditorPlayer::Standing s = b < p.relations.size() ? p.relations[b] : EditorPlayer::Standing{};
        const std::size_t now = !s.peace ? 0 : s.alliance ? 3 : s.trade ? 2 : 1;
        const std::size_t next = step(now, 4, forward);
        s.peace = next > 0;
        s.trade = next >= 2;
        s.alliance = next == 3;
        EditorRequest r{EditorRequest::Kind::SetRelations};
        r.player.slot = p.slot;
        r.player.relations = {s};
        r.index = model.player_slots[b].slot;
        return r;
    }
    known = false;
    return std::nullopt;
}

}  // namespace o1602::app
