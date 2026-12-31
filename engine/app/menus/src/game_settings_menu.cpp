// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_settings_menu.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

using Id = ui::Form::Id;
using Tone = ui::Form::Tone;
using ui::Align;
using ui::Rect;

constexpr Id kOriginal = 50;
constexpr Id kDefaults = 51;
constexpr Id kBack = 52;
constexpr Id kStart = 53;
constexpr Id kVictory = 54;            // the page of the victory conditions
constexpr Id kVictoryOff = 55;         // all of them off
constexpr Id kBugs = 56;               // the page of the original's bugs
constexpr Id kBugsOriginal = 57;       // all of them as in the original
constexpr Id kBugsFixed = 58;          // all of them fixed
constexpr Id kIslands = 59;            // the page of the islands
constexpr Id kReroll = 60;             // another world for the preview
constexpr Id kDisasters = 61;          // the page of the disasters
constexpr Id kDisastersOriginal = 62;  // all of them as in the original
constexpr Id kBalance = 63;            // the page of Open1602's balance changes
constexpr Id kBalanceOriginal = 64;    // all of them off, as in the original
constexpr Id kBalanceAll = 65;         // all of them on
constexpr Id kMatch = 66;              // the page of the match
constexpr Id kMatchOn = 67;
constexpr Id kMatchMoney = 68;
constexpr Id kMatchUnlock = 69;
constexpr Id kMatchTwo = 70;     // two teams
constexpr Id kMatchAlone = 71;   // everyone for themselves
constexpr Id kItem = 100;        // + SetupItem
constexpr Id kSeatBanner = 300;  // + seat
constexpr Id kSeatKind = 320;    // + seat
constexpr Id kSeatTeam = 340;    // + seat
constexpr Id kSeatLevel = 360;   // + seat
static_assert(kItem + static_cast<Id>(kSetupItems) <= kSeatBanner && sim::kMaxPlayers <= 20);

// The frame and the bottom row, as the multiplayer menu's.
constexpr Rect kScreen{16, 16, 992, 736};
constexpr Rect kHeading{40, 28, 540, 40};
constexpr std::int32_t kBottomY = 690;
constexpr std::int32_t kHintY = 592;  ///< the hint's top when the groups end above it

// The endless game's left column (four groups) and right column (two long ones, eighteen rows) end
// where the hint still has a line above the buttons.
constexpr std::int32_t kTop = 76;
constexpr std::int32_t kGap = 6;
constexpr std::int32_t kRowH = 27;            // room for a line of hint or error below the endless game's items (FB-32)
constexpr std::int32_t kGroupW = 464;         ///< a column: its frame
constexpr std::int32_t kRowW = kGroupW - 28;  ///< a row in it: label, a gap of 4 and value
constexpr std::int32_t kTextPadding = 8;      ///< ui::Form's text from the edges of its box
constexpr std::int32_t kMinLabelW = 150;
constexpr std::int32_t kMinValueW = 170;

struct Group {
    std::string_view heading;
    SetupItem first;
    SetupItem last;  ///< inclusive
    std::int32_t x;  ///< the column; the groups of a column follow each other from the top
};

constexpr std::int32_t kLeft = 40;
constexpr std::int32_t kRight = kLeft + kGroupW + 16;

// Economy, limits and nature on the left, the world and the opponents on the right; the disasters
// have a page of their own, its way below the nature, and so have the balance changes, their way
// below the economy.
constexpr Group kGroups[] = {
    {"setup.group.economy", SetupItem::Refund, SetupItem::TradeCarts, kLeft},
    {"setup.group.limits", SetupItem::Ships, SetupItem::ComputerCities, kLeft},
    {"setup.group.nature", SetupItem::FertileFields, SetupItem::FertileFields, kLeft},
    {"setup.group.world", SetupItem::Map, SetupItem::Resources, kRight},
    {"setup.group.opponents", SetupItem::ComputerPlayers, SetupItem::Reveal, kRight},
    // Where there is no page of the islands (a scenario, a savegame): its two items of the map's view here.
    {"setup.group.map_view", SetupItem::RevealResources, SetupItem::MapVisibility, kRight},
};

// The victory conditions, after the endless games of Anno 1503, 1701 and 1404: population and
// wealth on the left, power and the end of the game on the right.
constexpr Group kVictoryGroups[] = {
    {"setup.group.population", SetupItem::WinInhabitants, SetupItem::WinClassInhabitants, kLeft},
    {"setup.group.wealth", SetupItem::WinMoney, SetupItem::WinBalance, kLeft},
    {"setup.group.power", SetupItem::WinIslands, SetupItem::WinMonument, kRight},
    {"setup.group.end", SetupItem::WinTimeLimit, SetupItem::WinComputers, kRight},
};

// The bugs of the original a game can bring back, by what they touch; the computer players
// (ClassicAi) have their row with the opponents on the first page, the page's presets switch them too.
constexpr Group kBugGroups[] = {
    {"setup.group.disasters", SetupItem::BugFireRisk, SetupItem::BugRobberFlight, kLeft},
    {"setup.group.construction", SetupItem::BugGoldsheep, SetupItem::BugInfertileFields, kLeft},
    {"setup.group.ships", SetupItem::BugRemoteTrade, SetupItem::BugSmallYardWarships, kRight},
    {"setup.group.opponents", SetupItem::BugNativeLand, SetupItem::BugTowersNearEnemies, kRight},
    // Not a bug, but a trick of the original: its cheats (with the code, from the start, or never).
    {"setup.group.cheats", SetupItem::Cheats, SetupItem::Cheats, kRight},
};

// Open1602's changes to the balance, each on its own.
constexpr Group kBalanceGroups[] = {
    {"setup.group.balance", SetupItem::BalanceBread, SetupItem::StrickenStay, kLeft},
};

// The disasters and how often they come.
constexpr Group kDisasterGroups[] = {
    {"setup.group.disasters", SetupItem::Droughts, SetupItem::Fires, kLeft},
};

// The islands: what kind of world, the land and its sizes, and what is on the islands; on the
// right the preview and below it the sliders of the ore mountains and the lakes.
constexpr Group kIslandGroups[] = {
    {"setup.group.island_shapes", SetupItem::IslandPreset, SetupItem::Outline, kLeft},
    {"setup.group.island_sizes", SetupItem::LandShare, SetupItem::IslandGap, kLeft},
    {"setup.group.island_nature", SetupItem::Forest, SetupItem::MapVisibility, kLeft},
    {"setup.group.island_terrain", SetupItem::OreMountains, SetupItem::Lakes, kRight},
};

// The preview: its frame in the right column, the picture inside it at most this large.
constexpr std::int32_t kPreviewW = kGroupW - 24;
constexpr std::int32_t kPreviewH = 320;
/// The preview's frame, high.
constexpr std::int32_t kPreviewFrameH = 12 + kPreviewH + 8 + 26 + 8 + 44 + 12;
/// The value beside a slider ("300 %").
constexpr std::int32_t kSliderValueW = 80;
/// The starting money the page of the match offers; before them "as the game".
constexpr std::array<std::int32_t, 9> kStartMoney = {5'000,   10'000,  20'000,  30'000,   50'000,
                                                     100'000, 250'000, 500'000, 1'000'000};

/// The value after or before `value` of `count`, round about.
std::size_t step(std::size_t value, std::size_t count, bool forward) {
    return (value + (forward ? 1 : count - 1)) % count;
}

/// The banners of a new endless game's players, the human first (sim::start_new_game).
std::vector<sim::BannerId> endless_banners(sim::BannerId human, std::size_t players) {
    std::vector<sim::BannerId> banners{human};
    for (sim::BannerId b = 0; banners.size() < std::min<std::size_t>(players, sim::kOriginalPlayers); ++b) {
        // With a further colour the human leaves the first of the original's to a further player.
        if (b != (human < sim::kOriginalPlayers ? human : 0)) {
            banners.push_back(b);
        }
    }
    for (std::size_t n = sim::kOriginalPlayers; n < players; ++n) {
        const auto b = static_cast<sim::BannerId>(sim::kFirstExtraBanner + (n - sim::kOriginalPlayers));
        banners.push_back(b == human ? sim::BannerId{0} : b);
    }
    return banners;
}

constexpr std::int32_t kCell = 2;  ///< design units of one cell of the picture

/// The value of a slider item for its knob at `position` (0..1): the nearest step.
std::size_t slider_choice(SetupItem item, double position) {
    const std::size_t n = setup_choices(item);
    if (n < 2) {
        return 0;
    }
    const double at = std::clamp(position, 0.0, 1.0) * static_cast<double>(n - 1);
    return std::min(n - 1, static_cast<std::size_t>(std::lround(at)));
}

std::string_view title_key(SetupScope scope) {
    switch (scope) {
        case SetupScope::MultiplayerEndless:
            return "setup.title.multiplayer";
        case SetupScope::Scenario:
            return "setup.title.scenario";
        case SetupScope::Savegame:
            return "setup.title.savegame";
        case SetupScope::Endless:
            break;
    }
    return "setup.title";
}

std::string_view hint_key(SetupScope scope) {
    switch (scope) {
        case SetupScope::MultiplayerEndless:
            return ui::steppers() ? "setup.hint.multiplayer.touch" : "setup.hint.multiplayer";
        case SetupScope::Scenario:
            return ui::steppers() ? "setup.hint.scenario.touch" : "setup.hint.scenario";
        case SetupScope::Savegame:
            return "setup.hint.savegame";
        case SetupScope::Endless:
            break;
    }
    return ui::steppers() ? "setup.hint.touch" : "setup.hint";
}

}  // namespace

GameSettingsMenu::~GameSettingsMenu() {
    // A preview being made still uses the maker: stop it and wait for it, which takes at most
    // the island being made.
    if (m_pending.valid()) {
        m_stop->store(true);
        m_pending.wait();
    }
}

void GameSettingsMenu::wait_preview() {
    // The preview being made may be of settings since changed: then the next one starts when it
    // is done. Wait until the preview is of the settings as they are.
    update_preview();
    while (m_pending.valid()) {
        m_pending.wait();
        update_preview();
    }
}

void GameSettingsMenu::update_preview() {
    const annokit::core::Error preview_failed =
        annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not enough memory for the preview");
    if (m_pending.valid() && m_pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        annokit::core::Result<sim::WorldPreview> made = preview_failed;
        try {
            made = m_pending.get();
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch)
            // No memory for a world this large: the menu says so, and the settings can be changed.
        }
        if (made) {
            m_preview = std::move(made).value();
            m_preview_error.clear();
            picture(*m_preview);
        } else if (made.error().code == annokit::core::ErrorCode::Cancelled) {
            m_preview_key.clear();  // the last one shown stays until the next is made
        } else {
            m_preview.reset();
            m_preview_error = made.error().message;
        }
    }
    const bool made = m_scope == SetupScope::Endless || m_scope == SetupScope::MultiplayerEndless;
    if (!m_maker || !made || (m_page != Page::Islands && m_page != Page::Match)) {
        return;
    }
    // The world follows from the world's settings, the seed and the level.
    EndlessSetup world = m_setup;
    world.match = {};  // the seats change nothing of it
    const std::string key = write_setup(world) + std::to_string(m_setup.world_seed) + "/" + std::to_string(m_level) +
                            (m_setup.own_world ? "/own" : "/original");
    if (m_pending.valid()) {
        // One of settings since changed stops soon; the next one when it has.
        if (key != m_preview_key) {
            m_stop->store(true);
        }
        return;
    }
    if (key == m_preview_key) {
        return;
    }
    m_preview_key = key;
    m_stop = std::make_shared<std::atomic<bool>>(false);
    try {
        m_pending = std::async(std::launch::async, m_maker, m_setup, m_level, m_stop);
    } catch (const std::system_error&) {  // no thread
        m_preview.reset();
        m_preview_error = preview_failed.message;
    }
}

void GameSettingsMenu::picture(const sim::WorldPreview& p) {
    m_runs.clear();
    m_picture_w = 0;
    m_picture_h = 0;
    if (p.width == 0 || p.height == 0) {
        return;
    }
    // As large as fits, the map's shape kept; in cells of kCell units.
    const double scale = std::min(static_cast<double>(kPreviewW) / p.width, static_cast<double>(kPreviewH) / p.height);
    const auto cols = std::max<std::int32_t>(1, static_cast<std::int32_t>(p.width * scale) / kCell);
    const auto rows = std::max<std::int32_t>(1, static_cast<std::int32_t>(p.height * scale) / kCell);
    m_picture_w = cols * kCell;
    m_picture_h = rows * kCell;
    // A cell shows the most telling of its tiles, so that a small island or a village stays in sight.
    using Tile = sim::WorldPreview::Tile;
    constexpr std::array<std::uint8_t, sim::WorldPreview::kTiles> kWeight = {0, 1, 3, 2, 4, 5, 6};
    for (std::int32_t r = 0; r < rows; ++r) {
        const auto y0 = static_cast<std::uint32_t>(std::int64_t{r} * p.height / rows);
        const auto y1 = std::max(y0 + 1, static_cast<std::uint32_t>(std::int64_t{r + 1} * p.height / rows));
        Run run;
        run.y = r * kCell;
        for (std::int32_t c = 0; c < cols; ++c) {
            const auto x0 = static_cast<std::uint32_t>(std::int64_t{c} * p.width / cols);
            const auto x1 = std::max(x0 + 1, static_cast<std::uint32_t>(std::int64_t{c + 1} * p.width / cols));
            Tile best = Tile::Sea;
            for (std::uint32_t y = y0; y < y1 && y < p.height; ++y) {
                for (std::uint32_t x = x0; x < x1 && x < p.width; ++x) {
                    const Tile t = p.at(x, y);
                    if (kWeight[static_cast<std::size_t>(t)] > kWeight[static_cast<std::size_t>(best)]) {
                        best = t;
                    }
                }
            }
            const std::uint8_t colour = m_colours[static_cast<std::size_t>(best)];
            if (run.w > 0 && run.colour == colour) {
                run.w += kCell;
            } else {
                if (run.w > 0) {
                    m_runs.push_back(run);
                }
                run.x = c * kCell;
                run.w = kCell;
                run.colour = colour;
            }
        }
        m_runs.push_back(run);
    }
    // The starts as small squares.
    for (const auto& st : p.starts) {
        const auto x = static_cast<std::int32_t>(std::int64_t{st.x} * m_picture_w / p.width);
        const auto y = static_cast<std::int32_t>(std::int64_t{st.y} * m_picture_h / p.height);
        for (std::int32_t dy = -3; dy <= 3; ++dy) {
            const std::int32_t yy = y + dy;
            if (yy >= 0 && yy < m_picture_h) {
                m_runs.push_back(Run{std::max(0, x - 3), yy, std::min(7, m_picture_w - std::max(0, x - 3)),
                                     m_colours[sim::WorldPreview::kTiles]});
            }
        }
    }
}

void GameSettingsMenu::layout_preview(std::int32_t x, std::int32_t y) {
    ui::Form& f = m_form;
    const std::int32_t group_w = kGroupW + m_extra / 2;
    f.panel(Rect{x, y, group_w, kPreviewFrameH});
    const Rect area{x + 12, y + 12, group_w - 24, kPreviewH};
    update_preview();
    if (m_preview && m_picture_w > 0) {
        const std::int32_t left = area.x + (area.w - m_picture_w) / 2;
        const std::int32_t top = area.y + (area.h - m_picture_h) / 2;
        for (const Run& r : m_runs) {
            f.swatch(Rect{left + r.x, top + r.y, r.w, r.y + kCell <= m_picture_h ? kCell : 1}, r.colour);
        }
    }
    const std::int32_t text_y = area.y + area.h + 8;
    std::string status;
    const bool made = m_scope == SetupScope::Endless || m_scope == SetupScope::MultiplayerEndless;
    if (!m_maker && made) {
        status.clear();
    } else if (m_pending.valid()) {
        status = ui::tr("setup.preview.busy");
    } else if (!m_preview_error.empty()) {
        status = ui::tr("setup.preview.failed", {m_preview_error});
    } else if (m_preview) {
        const std::uint64_t area_tiles = std::uint64_t{m_preview->width} * m_preview->height;
        status = ui::tr("setup.preview.stats",
                        {std::to_string(m_preview->islands), std::to_string((m_preview->land * 100 + area_tiles / 2) /
                                                                            std::max<std::uint64_t>(area_tiles, 1))});
    }
    f.label(Rect{x + 12, text_y, group_w - 24, 26}, status, Align::Left,
            m_preview_error.empty() ? Tone::Normal : Tone::Warning);
    if (!made) {
        return;  // a scenario's map
    }
    const std::int32_t button_y = text_y + 34;
    // A multiplayer game's world number as its "world number" field shows it.
    char seed[24];
    std::snprintf(seed, sizeof(seed), m_scope == SetupScope::MultiplayerEndless ? "%llu" : "%llX",
                  static_cast<unsigned long long>(m_setup.world_seed));
    f.label(Rect{x + 12, button_y, group_w - 24 - 200, 44}, ui::tr("setup.preview.seed", {seed}), Align::Left,
            Tone::Dim);
    m_tips.push_back(Tip{Rect{x + group_w - 12 - 190, button_y, 190, 44}, "setup.preview.reroll"});
    f.button(kReroll, Rect{x + group_w - 12 - 190, button_y, 190, 44}, ui::tr("setup.preview.reroll"),
             m_mode != Mode::View && m_reroll);
}

std::uint64_t GameSettingsMenu::new_seed() const {
    std::random_device device;
    if (m_scope == SetupScope::MultiplayerEndless) {
        return device() % kMultiplayerSeeds;
    }
    return (std::uint64_t{device()} << 32U) | device();
}

bool GameSettingsMenu::back() noexcept {
    if (m_page != Page::Settings) {
        m_page = Page::Settings;
        return true;
    }
    return false;
}

std::vector<ui::DrawItem> GameSettingsMenu::draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    m_label_font = m_font >= 0 && m_font < static_cast<std::int32_t>(fonts.size())
                       ? fonts[static_cast<std::size_t>(m_font)]
                       : nullptr;
    layout();
    layout_tooltip();
    std::vector<ui::DrawItem> items = m_form.draw(fonts);
    for (ui::DrawItem& d : items) {
        d.x -= overhang();
    }
    return items;
}

std::int32_t GameSettingsMenu::overhang() const noexcept {
    return ui::to_pixels(m_extra / 2, m_form.scale());
}

void GameSettingsMenu::layout_tooltip() {
    m_tip_shown.clear();
    const Tip* under = nullptr;
    if (m_mouse) {
        for (const Tip& t : m_tips) {
            if (t.area.contains(m_mouse->first, m_mouse->second)) {
                under = &t;
            }
        }
    }
    const auto now = std::chrono::steady_clock::now();
    const std::string key = under != nullptr ? under->key : std::string{};
    if (key != m_tip_key) {
        m_tip_key = key;
        m_tip_since = now;
        m_tip_dismissed = false;
    }
    if (under == nullptr || m_tip_dismissed || now - m_tip_since < m_tip_delay) {
        return;
    }
    m_tip_shown = under->key + ".tip";
    m_form.tooltip(under->area, ui::tr(m_tip_shown));
}

GameSettingsMenu::Result GameSettingsMenu::mouse(std::int32_t x, std::int32_t y, bool down, ui::MouseButton button) {
    layout();
    x += overhang();
    const double scale = m_form.scale() > 0.0 ? m_form.scale() : 1.0;
    m_mouse.emplace(static_cast<std::int32_t>(x / scale), static_cast<std::int32_t>(y / scale));
    if (down) {
        m_tip_dismissed = true;  // a click is not reading: the explanation goes away
    }
    const auto id = m_form.mouse(x, y, down, button);
    if (!id) {
        return Result::None;
    }
    const bool editable = m_mode != Mode::View;
    if (*id == kMatch) {
        open_match();
    } else if (m_page == Page::Match && click_match(*id)) {
        return Result::None;
    } else if (*id >= kItem && *id < kItem + static_cast<Id>(kSetupItems)) {
        const auto item = static_cast<SetupItem>(*id - kItem);
        if (editable && setup_item_open(m_setup, m_scope, item)) {
            if (setup_item_slider(item)) {
                // The slider, let go: the nearest of the item's values.
                choose(m_setup, item, slider_choice(item, m_form.slid_to()));
            } else if (m_form.clicked_with() == ui::MouseButton::Right) {
                choose_previous(m_setup, item);
            } else {
                choose_next(m_setup, item);
            }
        }
    } else if (*id == kVictory) {
        m_page = Page::Victory;
    } else if (*id == kVictoryOff && editable) {
        m_setup.rules.victory = {};
    } else if (*id == kBugs) {
        m_page = Page::Bugs;
    } else if (*id == kDisasters) {
        m_page = Page::Disasters;
    } else if (*id == kDisastersOriginal && editable) {
        m_setup.rules = original_disasters(m_setup.rules);
    } else if (*id == kBalance) {
        m_page = Page::Balance;
    } else if (*id == kBalanceOriginal && editable) {
        m_setup.rules = original_balance(m_setup.rules);
    } else if (*id == kBalanceAll && editable) {
        m_setup.rules = open1602_balance(m_setup.rules);
    } else if (*id == kIslands) {
        m_page = Page::Islands;
        if (m_setup.world_seed == 0 && editable && m_scope != SetupScope::MultiplayerEndless) {
            // The preview's world is the game's: a number for it now. A multiplayer game has its
            // number already (0 is one of them).
            m_setup.world_seed = new_seed();
        }
    } else if (*id == kReroll && editable && m_reroll) {
        m_setup.world_seed = new_seed();
    } else if (*id == kBugsOriginal && editable) {
        m_setup.rules.bugs = sim::OriginalBugs::all();
    } else if (*id == kBugsFixed && editable) {
        m_setup.rules.bugs = {};
    } else if (*id == kOriginal && editable) {
        m_setup = keep_decided(EndlessSetup::original(m_scope));
    } else if (*id == kDefaults && editable) {
        m_setup = defaults();
    } else if (*id == kBack) {
        return back() ? Result::None : Result::Back;
    } else if (*id == kStart && editable) {
        m_error.clear();
        return Result::Start;
    }
    return Result::None;
}

EndlessSetup GameSettingsMenu::keep_decided(EndlessSetup preset) const {
    // The presets are rules; the victory conditions, the game's goal, stay as chosen.
    preset.rules.victory = m_setup.rules.victory;
    preset.match = m_setup.match;
    preset.match_banners = m_setup.match_banners;
    if (m_scope == SetupScope::MultiplayerEndless) {
        // The players are the lobby's, whatever the preset says.
        preset = multiplayer_setup(preset, m_setup.world.players);
    }
    return preset;
}

EndlessSetup GameSettingsMenu::defaults() const {
    EndlessSetup setup = EndlessSetup::defaults(m_scope);
    if (m_mode == Mode::Apply) {  // a scenario for several players, as their endless game
        setup.rules.cheats = EndlessSetup::defaults(SetupScope::MultiplayerEndless).rules.cheats;
    }
    return keep_decided(setup);
}

std::vector<SetupSlot> GameSettingsMenu::slots() const {
    std::vector<SetupSlot> out;
    if (m_map && !m_map->slots.empty()) {
        out = m_map->slots;
    } else {
        // A new endless game's: on the original's maps four, and the lobby's slots are its own to close.
        const std::size_t players = m_setup.own_world ? m_setup.world.players : sim::kOriginalPlayers;
        const bool alone = m_scope == SetupScope::Endless;
        for (const sim::BannerId b : endless_banners(alone ? m_banner : sim::BannerId{0}, players)) {
            out.push_back(SetupSlot{b, {}, alone && out.empty(), alone && !out.empty(), false});
        }
    }
    out.resize(std::min(out.size(), sim::kMaxPlayers));
    if (m_setup.match_banners.size() == out.size()) {
        for (std::size_t k = 0; k < out.size(); ++k) {
            out[k].banner = m_setup.match_banners[k];
        }
    }
    return out;
}

std::size_t GameSettingsMenu::sides() const {
    const std::vector<SetupSlot> rows = slots();
    sim::MatchSetup match = m_setup.match;
    for (std::size_t k = 0; k < rows.size(); ++k) {
        match.seats[k].closed = rows[k].closed || (rows[k].closable && match.seats[k].closed);
    }
    return match_sides(match, rows.size());
}

void GameSettingsMenu::open_match() {
    m_page = Page::Match;
    if (!m_map && m_map_reader) {
        m_map = m_map_reader();
        if (m_map->preview) {
            m_preview = std::move(m_map->preview);
            m_preview_error.clear();
            picture(*m_preview);
        }
        // A map with teams or strengths of its own begins with them.
        sim::MatchSetup& match = m_setup.match;
        const bool teams = std::ranges::any_of(m_map->slots, [](const SetupSlot& s) { return s.team != 0; });
        if (!match.on &&
            (teams || std::ranges::any_of(m_map->slots, [](const SetupSlot& s) { return s.ai_level != 0; }))) {
            for (std::size_t k = 0; k < std::min(m_map->slots.size(), match.seats.size()); ++k) {
                match.seats[k].team = teams ? m_map->slots[k].team : match.seats[k].team;
                match.seats[k].ai_level = m_map->slots[k].ai_level;
            }
        }
    }
    if (m_setup.world_seed == 0 && m_mode != Mode::View && m_scope == SetupScope::Endless) {
        m_setup.world_seed = new_seed();  // the preview's world is the game's
    }
}

bool GameSettingsMenu::click_match(Id id) {
    const bool forward = m_form.clicked_with() != ui::MouseButton::Right;
    sim::MatchSetup& match = m_setup.match;
    if (m_mode == Mode::View) {
        return false;
    }
    if (id == kMatchOn) {
        set_match(m_setup, m_scope, !match.on);
        return true;
    }
    if (id == kMatchMoney) {
        // "As the game" first; a value none of these is steps from the nearest below it.
        const auto above = std::upper_bound(kStartMoney.begin(), kStartMoney.end(), match.money.value_or(-1));
        const std::size_t next =
            step(static_cast<std::size_t>(above - kStartMoney.begin()), kStartMoney.size() + 1, forward);
        match.money = next == 0 ? std::nullopt : std::optional(kStartMoney[next - 1]);
        return true;
    }
    if (id == kMatchUnlock) {
        const std::size_t next =
            step(match.unlock ? std::size_t{*match.unlock} + 1 : 0, std::size_t{sim::kMaxUnlockStage} + 2, forward);
        match.unlock = next == 0 ? std::nullopt : std::optional(static_cast<std::uint8_t>(next - 1));
        return true;
    }
    if (id == kMatchTwo) {
        const auto teams = sim::MatchSetup::every_other();
        for (std::size_t k = 0; k < teams.size(); ++k) {
            match.seats[k].team = teams[k].team;
        }
        return true;
    }
    if (id == kMatchAlone) {
        for (std::size_t k = 0; k < match.seats.size(); ++k) {
            match.seats[k].team = static_cast<std::uint8_t>(k + 1);
        }
        return true;
    }
    const std::vector<SetupSlot> rows = slots();
    const auto seat = [&](Id first) -> std::optional<std::size_t> {
        return id >= first && id < first + static_cast<Id>(rows.size())
                   ? std::optional(static_cast<std::size_t>(id - first))
                   : std::nullopt;
    };
    if (const auto k = seat(kSeatBanner)) {
        // The next colour; the row that has it takes this one's.
        std::vector<sim::BannerId> banners;
        for (const SetupSlot& s : rows) {
            banners.push_back(s.banner.value_or(0));
        }
        const sim::BannerId now = banners[*k];
        const std::size_t at = now < sim::kOriginalPlayers ? now : now - sim::kFirstExtraBanner + sim::kOriginalPlayers;
        const std::size_t next = step(at, sim::kMaxPlayers, forward);
        const auto banner = static_cast<sim::BannerId>(
            next < sim::kOriginalPlayers ? next : sim::kFirstExtraBanner + (next - sim::kOriginalPlayers));
        std::ranges::replace(banners, banner, now);
        banners[*k] = banner;
        m_setup.match_banners = std::move(banners);
    } else if (const auto kind = seat(kSeatKind)) {
        match.seats[*kind].closed = !match.seats[*kind].closed;
    } else if (const auto team = seat(kSeatTeam)) {
        std::uint8_t& t = match.seats[*team].team;
        t = static_cast<std::uint8_t>(step(std::min<std::size_t>(t, rows.size()), rows.size() + 1, forward));
    } else if (const auto level = seat(kSeatLevel)) {
        std::uint8_t& l = match.seats[*level].ai_level;
        l = static_cast<std::uint8_t>(step(l, std::size_t{sim::Player::kAiLevels} + 1, forward));
    } else {
        return false;
    }
    return true;
}

void GameSettingsMenu::layout_match() {
    ui::Form& f = m_form;
    const sim::MatchSetup& match = m_setup.match;
    const bool editable = m_mode != Mode::View;
    const std::int32_t group_w = kGroupW + m_extra / 2;
    const std::int32_t row_w = kRowW + m_extra / 2;
    const std::int32_t x = kLeft + 12;
    const auto tip = [&](Rect area, std::string_view key) { m_tips.push_back(Tip{area, std::string(key)}); };
    f.label(kHeading, ui::tr("setup.title.match"), Align::Left, Tone::Heading);

    // What every player starts with.
    f.panel(Rect{kLeft, kTop, group_w, 8 + 3 * kRowH});
    const auto setting = [&](std::int32_t row, Id id, std::string_view key, const std::string& value, bool enabled) {
        const std::int32_t y = kTop + 4 + row * kRowH;
        const std::int32_t label_w = row_w / 2;
        tip(Rect{x, y, row_w, kRowH - 4}, key);
        if (!editable) {
            f.entry(Rect{x, y, row_w, kRowH - 4}, ui::tr(key), value, enabled ? Tone::Normal : Tone::Dim,
                    enabled ? Tone::Normal : Tone::Dim);
            return;
        }
        f.label(Rect{x, y, label_w, kRowH - 4}, ui::tr(key), Align::Left, enabled ? Tone::Normal : Tone::Dim);
        f.cycle_button(id, Rect{x + label_w + 4, y, row_w - label_w - 4, kRowH - 6}, value, enabled);
    };
    const std::string as_given = ui::tr(m_scope == SetupScope::Scenario ? "setup.match.map" : "setup.match.game");
    setting(0, kMatchOn, "setup.match.mode", ui::tr(match.on ? "setup.match" : "setup.match.off"), true);
    setting(1, kMatchMoney, "setup.match.money", match.money ? std::to_string(*match.money) : as_given, match.on);
    setting(2, kMatchUnlock, "setup.match.unlock",
            match.unlock ? ui::tr("editor.players.unlock." + std::to_string(*match.unlock)) : as_given, match.on);

    // The players: colour, who plays, team and strength.
    const std::vector<SetupSlot> rows = slots();
    const std::int32_t table_y = kTop + 8 + 3 * kRowH + kGap;
    f.panel(Rect{kLeft, table_y, group_w, 40 + static_cast<std::int32_t>(rows.size()) * kRowH});
    constexpr std::int32_t kTeamW = 86;
    constexpr std::int32_t kLevelW = 130;
    const std::int32_t who_x = x + 34;
    const std::int32_t level_x = x + row_w - kLevelW;
    const std::int32_t team_x = level_x - 4 - kTeamW;
    const std::int32_t who_w = team_x - 4 - who_x;
    f.label(Rect{x, table_y + 4, team_x - x, 30}, ui::tr("setup.match.players"), Align::Left, Tone::Heading);
    f.label(Rect{team_x, table_y + 4, kTeamW, 30}, ui::tr("setup.match.team"), Align::Left, Tone::Heading);
    f.label(Rect{level_x, table_y + 4, kLevelW, 30}, ui::tr("setup.match.level"), Align::Left, Tone::Heading);
    tip(Rect{team_x, table_y + 4, kTeamW, 30}, "setup.match.team");
    tip(Rect{level_x, table_y + 4, kLevelW, 30}, "setup.match.level");
    for (std::size_t k = 0; k < rows.size(); ++k) {
        const SetupSlot& slot = rows[k];
        const sim::MatchSetup::Seat& seat = match.seats[k];
        const bool closed = slot.closed || (slot.closable && seat.closed);
        const bool on = match.on && !closed;
        const Tone tone = on ? Tone::Normal : Tone::Dim;
        const auto n = static_cast<Id>(k);
        const std::int32_t y = table_y + 38 + static_cast<std::int32_t>(k) * kRowH;
        const std::int32_t h = kRowH - 6;
        // Alone everyone's colour is the player's to choose; in a lobby each has theirs.
        if (slot.banner && editable && m_mode == Mode::Start) {
            f.cycle_button(kSeatBanner + n, Rect{x, y, 30, h}, {}, on, false);
        }
        if (slot.banner) {
            f.swatch(Rect{x + 4, y + 4, 22, h - 8},
                     *slot.banner < m_banner_colours.size() ? m_banner_colours[*slot.banner] : 0);
        }
        const std::string who = closed               ? ui::tr("setup.match.closed")
                                : !slot.name.empty() ? slot.name
                                : slot.human         ? ui::tr("setup.match.you")
                                : slot.closable || m_scope == SetupScope::Scenario
                                    ? ui::tr("setup.match.computer")
                                    : ui::tr("setup.match.player", {std::to_string(k + 1)});
        const std::string team = seat.team == 0 ? ui::tr("setup.match.no_team") : std::to_string(seat.team);
        const std::string level = seat.ai_level == 0                      ? ui::tr("setup.match.level.game")
                                  : seat.ai_level <= m_level_names.size() ? m_level_names[seat.ai_level - 1U]
                                                                          : std::to_string(seat.ai_level);
        if (editable && slot.closable && !slot.human) {
            f.button(kSeatKind + n, Rect{who_x, y, who_w, h}, who, match.on);
        } else {
            f.label(Rect{who_x, y, who_w, h}, who, Align::Left, tone);
            if (editable && !slot.human && m_scope == SetupScope::Scenario && m_mode == Mode::Start) {
                tip(Rect{who_x, y, who_w, h}, "setup.match.city");
            }
        }
        if (editable) {
            f.cycle_button(kSeatTeam + n, Rect{team_x, y, kTeamW, h}, team, on);
        } else {
            f.label(Rect{team_x, y, kTeamW, h}, team, Align::Left, tone);
        }
        if (slot.human) {
            continue;
        }
        if (editable) {
            f.cycle_button(kSeatLevel + n, Rect{level_x, y, kLevelW, h}, level, on);
        } else {
            f.label(Rect{level_x, y, kLevelW, h}, level, Align::Left, tone);
        }
    }
    if (m_scope != SetupScope::Scenario || m_preview) {
        layout_preview(kRight + m_extra / 2, kTop);
    }
    // What keeps the match from being one first, else the hint.
    const char* problem = !match.on                       ? nullptr
                          : m_setup.rules.bugs.classic_ai ? "setup.match.classic"
                          : sides() < 2                   ? "setup.match.one_side"
                                                          : nullptr;
    f.paragraph(Rect{40, kHintY, 944 + m_extra, kBottomY - 4 - kHintY},
                ui::tr(problem != nullptr ? problem : "setup.hint.match"),
                problem != nullptr ? Tone::Warning : Tone::Dim);
    f.button(kBack, Rect{40, kBottomY, 180, 44}, ui::tr("setup.back"));
    if (!editable) {
        return;
    }
    f.button(kMatchTwo, Rect{260 + m_extra / 3, kBottomY, 240, 44}, ui::tr("setup.match.two"), match.on);
    f.button(kMatchAlone, Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, ui::tr("setup.match.alone"), match.on);
    f.button(kStart, Rect{804 + m_extra, kBottomY, 180, 44},
             ui::tr(m_mode == Mode::Apply ? "setup.apply" : "setup.start"), true, true);
}

void GameSettingsMenu::layout() {
    ui::Form& f = m_form;
    f.clear();
    m_tips.clear();
    // On a wide screen both columns are wider, which the values get.
    const std::int32_t group_w = kGroupW + m_extra / 2;
    const std::int32_t row_w = kRowW + m_extra / 2;
    const auto column = [&](std::int32_t x) { return x == kRight ? kRight + m_extra / 2 : x; };
    const auto tip = [&](Rect area, std::string_view key) { m_tips.push_back(Tip{area, std::string(key)}); };
    f.panel(Rect{kScreen.x, kScreen.y, kScreen.w + m_extra, kScreen.h});
    if (m_page == Page::Match) {
        layout_match();
        return;
    }
    if (m_page == Page::Settings && m_scope != SetupScope::Savegame) {
        // The way to the page of the match, beside the heading: it changes what is played.
        const Rect button{kScreen.x + kScreen.w + m_extra - 24 - 400, kHeading.y, 400, 38};
        tip(button, "setup.match");
        f.button(kMatch, button, ui::tr("setup.match.open", {match_summary(m_setup, sides())}), true, m_setup.match.on);
    }
    const bool victory = m_page == Page::Victory;
    const bool bugs = m_page == Page::Bugs;
    const bool islands = m_page == Page::Islands;
    const bool disasters = m_page == Page::Disasters;
    const bool balance = m_page == Page::Balance;
    f.label(kHeading,
            ui::tr(victory     ? "setup.title.victory"
                   : bugs      ? "setup.title.bugs"
                   : islands   ? "setup.title.islands"
                   : disasters ? "setup.title.disasters"
                   : balance   ? "setup.title.balance"
                               : title_key(m_scope)),
            Align::Left, Tone::Heading);
    const bool editable = m_mode != Mode::View;
    std::int32_t left_y = kTop;
    std::int32_t right_y = kTop;
    const std::span<const Group> groups = victory     ? std::span<const Group>(kVictoryGroups)
                                          : bugs      ? std::span<const Group>(kBugGroups)
                                          : islands   ? std::span<const Group>(kIslandGroups)
                                          : disasters ? std::span<const Group>(kDisasterGroups)
                                          : balance   ? std::span<const Group>(kBalanceGroups)
                                                      : std::span<const Group>(kGroups);
    const bool islands_page = setup_item_offered(m_scope, SetupItem::IslandPreset);
    const auto offered = [&](const Group& g) {
        std::vector<SetupItem> items;
        if (m_page == Page::Settings && g.first == SetupItem::RevealResources && islands_page) {
            return items;  // on the islands' page
        }
        for (auto i = static_cast<std::int32_t>(g.first); i <= static_cast<std::int32_t>(g.last); ++i) {
            if (setup_item_offered(m_scope, static_cast<SetupItem>(i), m_setup.match.on)) {
                items.push_back(static_cast<SetupItem>(i));
            }
        }
        return items;
    };
    // The labels' column as wide as the longest label of the page (all languages and packages),
    // the values the rest; without a font as wide as nine units a byte, as ui::Form counts then.
    const bool victory_row = m_page == Page::Settings && victory_offered(m_scope, m_setup.match.on);
    // The way to the islands' page, below the world's items.
    const bool islands_row = m_page == Page::Settings && islands_page;
    // The way to the disasters' page, below the nature's items.
    const bool disasters_row = m_page == Page::Settings && setup_item_offered(m_scope, SetupItem::Plagues);
    // The way to the page of the balance changes, below the economy's items.
    const bool balance_row = m_page == Page::Settings && setup_item_offered(m_scope, SetupItem::BalanceBread);
    double longest = 0.0;
    const auto measure = [&](const std::string& label) {
        const double w = m_label_font != nullptr ? m_label_font->width(label) / m_label_font->design_scale()
                                                 : 9.0 * static_cast<double>(label.size());
        longest = std::max(longest, w);
    };
    for (const Group& g : groups) {
        for (const SetupItem item : offered(g)) {
            measure(setup_label(item));
        }
    }
    if (m_page == Page::Settings) {
        measure(ui::tr("setup.bugs"));
        if (victory_row) {
            measure(ui::tr("setup.victory"));
        }
        if (islands_row) {
            measure(ui::tr("setup.island_page"));
        }
        if (disasters_row) {
            measure(ui::tr("setup.disasters"));
        }
        if (balance_row) {
            measure(ui::tr("setup.balance"));
        }
    }
    if (islands) {
        // The preview first: the right column's groups follow below it.
        layout_preview(column(kRight), kTop);
        right_y = kTop + kPreviewFrameH + kGap;
    }
    const std::int32_t label_w = std::clamp(static_cast<std::int32_t>(std::ceil(longest)) + 2 * kTextPadding,
                                            kMinLabelW, row_w - 4 - kMinValueW);
    const std::int32_t value_w = row_w - 4 - label_w;
    // A group's frame and heading; the top of its first row.
    // Without a heading (the ways to the other pages) the frame holds just the rows.
    const auto group = [&](std::string_view heading, std::int32_t rows, std::int32_t x) {
        std::int32_t& y0 = x < kScreen.x + kScreen.w / 2 ? left_y : right_y;
        const std::int32_t head = heading.empty() ? 8 : 44;
        f.panel(Rect{x, y0, group_w, head + rows * kRowH});
        if (!heading.empty()) {
            f.label(Rect{x + 12, y0 + 6, row_w, 32}, ui::tr(heading), Align::Left, Tone::Heading);
        }
        const std::int32_t first = y0 + head - 4;
        y0 += head + rows * kRowH + kGap;
        return first;
    };
    // A row's label; the place of its value.
    const auto row = [&](std::int32_t x, std::int32_t y, const std::string& label, bool used) {
        f.label(Rect{x + 12, y, label_w, kRowH - 4}, label, Align::Left, used ? Tone::Normal : Tone::Dim);
        return Rect{x + 16 + label_w, y, value_w, kRowH - 6};
    };
    for (const Group& g : groups) {
        const std::vector<SetupItem> items = offered(g);
        if (items.empty()) {
            continue;
        }
        const bool world = g.first == SetupItem::Map && islands_row;
        const bool nature = g.first == SetupItem::FertileFields && disasters_row;
        const bool economy = g.first == SetupItem::Refund && balance_row;
        const std::int32_t extra = world || nature || economy ? 1 : 0;
        const std::int32_t top = group(g.heading, static_cast<std::int32_t>(items.size()) + extra, column(g.x));
        const std::int32_t extra_y = top + static_cast<std::int32_t>(items.size()) * kRowH;
        if (world) {
            tip(Rect{column(g.x) + 12, extra_y, row_w, kRowH - 4}, "setup.island_page");
            const Rect value = row(column(g.x), extra_y, ui::tr("setup.island_page"), m_setup.own_world);
            f.button(kIslands, value, ui::tr("setup.island_page.open", {islands_summary(m_setup)}));
        } else if (nature) {
            tip(Rect{column(g.x) + 12, extra_y, row_w, kRowH - 4}, "setup.disasters");
            const Rect value = row(column(g.x), extra_y, ui::tr("setup.disasters"), true);
            f.button(kDisasters, value, ui::tr("setup.disasters.open", {disasters_summary(m_setup.rules)}));
        } else if (economy) {
            tip(Rect{column(g.x) + 12, extra_y, row_w, kRowH - 4}, "setup.balance");
            const Rect value = row(column(g.x), extra_y, ui::tr("setup.balance"), true);
            f.button(kBalance, value, ui::tr("setup.balance.open", {balance_summary(m_setup.rules)}));
        }
        for (std::size_t i = 0; i < items.size(); ++i) {
            const SetupItem item = items[i];
            const bool used = setup_item_used(m_setup, item);
            const std::int32_t y = top + static_cast<std::int32_t>(i) * kRowH;
            tip(Rect{column(g.x) + 12, y, row_w, kRowH - 4}, setup_label_key(item));
            if (editable && setup_item_slider(item)) {
                // A slider, with its value beside it; while it is dragged the value it would take
                // (as the display settings' sliders).
                const bool open = setup_item_open(m_setup, m_scope, item);
                const Id id = kItem + static_cast<Id>(item);
                const Rect value = row(column(g.x), y, setup_label(item), used);
                std::string shown = setup_value(m_setup, item);
                if (const auto at = f.sliding(id)) {
                    shown = setup_value(item, slider_choice(item, *at));
                }
                const std::size_t n = setup_choices(item);
                const double position =
                    n > 1 ? static_cast<double>(setup_choice(m_setup, item)) / static_cast<double>(n - 1) : 0.0;
                f.slider(id, Rect{value.x, value.y, value.w - kSliderValueW, value.h}, position, open,
                         n > 1 ? 1.0 / static_cast<double>(n - 1) : 0.0);
                f.label(Rect{value.x + value.w - kSliderValueW, value.y, kSliderValueW, value.h}, shown, Align::Right,
                        used ? Tone::Normal : Tone::Dim);
            } else if (editable) {
                f.cycle_button(kItem + static_cast<Id>(item), row(column(g.x), y, setup_label(item), used),
                               setup_value(m_setup, item), setup_item_open(m_setup, m_scope, item));
            } else {
                // Only shown: the value may take the room the label leaves, not just a button's.
                const Tone tone = used ? Tone::Normal : Tone::Dim;
                f.entry(Rect{column(g.x) + 12, y, row_w, kRowH - 4}, setup_label(item), setup_value(m_setup, item),
                        tone, tone);
            }
        }
    }
    if (m_page == Page::Settings) {
        // Below the nature: the ways to the pages of the victory conditions and of the original's
        // bugs, each with what is chosen (to look at too, for a game that is only shown).
        std::int32_t top = group({}, victory_row ? 2 : 1, kLeft);
        if (victory_row) {
            tip(Rect{kLeft + 12, top, row_w, kRowH - 4}, "setup.victory");
            const Rect value = row(kLeft, top, ui::tr("setup.victory"), m_setup.rules.victory.active());
            f.button(kVictory, value, ui::tr("setup.victory.open", {victory_summary(m_setup.rules.victory)}));
            top += kRowH;
        }
        tip(Rect{kLeft + 12, top, row_w, kRowH - 4}, "setup.bugs");
        const Rect value = row(kLeft, top, ui::tr("setup.bugs"), page_bugs(m_setup.rules.bugs).count() != 0);
        f.button(kBugs, value, ui::tr("setup.bugs.open", {bugs_summary(m_setup.rules.bugs)}));
    }
    // The hint below the lower column; three lines of it fit above the buttons.
    const std::int32_t hint_y = std::max({kHintY, left_y, right_y});
    if (!m_error.empty()) {
        f.paragraph(Rect{40, hint_y, 944 + m_extra, kBottomY - 4 - hint_y}, m_error, Tone::Warning);
    } else {
        f.paragraph(Rect{40, hint_y, 944 + m_extra, kBottomY - 4 - hint_y},
                    ui::tr(victory     ? (editable ? "setup.hint.victory" : "setup.hint.victory.view")
                           : bugs      ? (editable ? "setup.hint.bugs" : "setup.hint.bugs.view")
                           : islands   ? (!m_setup.own_world ? "setup.hint.islands.original"
                                          : editable         ? "setup.hint.islands"
                                                             : "setup.hint.islands.view")
                           : disasters ? (editable ? "setup.hint.disasters" : "setup.hint.disasters.view")
                           : balance   ? (editable ? "setup.hint.balance" : "setup.hint.balance.view")
                                       : hint_key(m_scope)),
                    Tone::Dim);
    }
    f.button(kBack, Rect{40, kBottomY, 180, 44}, ui::tr("setup.back"));
    if (!editable) {
        return;
    }
    if (islands) {
        // The kinds of world are the page's first item.
    } else if (victory) {
        tip(Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, "setup.victory.off");
        f.button(kVictoryOff, Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, ui::tr("setup.victory.off"), true,
                 !m_setup.rules.victory.active());
    } else if (disasters) {
        tip(Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, "setup.disasters.all_original");
        f.button(kDisastersOriginal, Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44},
                 ui::tr("setup.disasters.all_original"), true, original_disasters(m_setup.rules) == m_setup.rules);
    } else if (balance) {
        tip(Rect{260 + m_extra / 3, kBottomY, 240, 44}, "setup.balance.all_original");
        f.button(kBalanceOriginal, Rect{260 + m_extra / 3, kBottomY, 240, 44}, ui::tr("setup.balance.all_original"),
                 true, original_balance(m_setup.rules) == m_setup.rules);
        tip(Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, "setup.balance.all_on");
        f.button(kBalanceAll, Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, ui::tr("setup.balance.all_on"), true,
                 open1602_balance(m_setup.rules) == m_setup.rules);
    } else if (bugs) {
        tip(Rect{260 + m_extra / 3, kBottomY, 240, 44}, "setup.bugs.all_original");
        f.button(kBugsOriginal, Rect{260 + m_extra / 3, kBottomY, 240, 44}, ui::tr("setup.bugs.all_original"), true,
                 page_bugs(m_setup.rules.bugs) == page_bugs(sim::OriginalBugs::all()));
        tip(Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, "setup.bugs.all_fixed");
        f.button(kBugsFixed, Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, ui::tr("setup.bugs.all_fixed"), true,
                 page_bugs(m_setup.rules.bugs) == sim::OriginalBugs{});
    } else {
        tip(Rect{260 + m_extra / 3, kBottomY, 240, 44}, "setup.original");
        f.button(kOriginal, Rect{260 + m_extra / 3, kBottomY, 240, 44}, ui::tr("setup.original"), true,
                 same_setup(m_setup, keep_decided(EndlessSetup::original(m_scope)), m_scope));
        tip(Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, "setup.defaults");
        f.button(kDefaults, Rect{520 + m_extra * 2 / 3, kBottomY, 240, 44}, ui::tr("setup.defaults"), true,
                 same_setup(m_setup, defaults(), m_scope));
    }
    f.button(kStart, Rect{804 + m_extra, kBottomY, 180, 44},
             ui::tr(m_mode == Mode::Apply ? "setup.apply" : "setup.start"), true, true);
}

}  // namespace o1602::app
