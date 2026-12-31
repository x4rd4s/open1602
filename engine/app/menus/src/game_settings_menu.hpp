// SPDX-License-Identifier: GPL-3.0-or-later
//
// The start dialog of a new game (ADR 0008): Open1602's own screen, the original has none. The
// settings in groups (economy, limits, disasters, world, opponents), each a button with its value;
// a left click chooses the next value, a right click the previous one. Presets for the original's
// rules and Open1602's defaults. The victory conditions of an endless game, the bugs of the
// original a game can bring back ("Original settings"), the disasters, Open1602's balance changes
// and the islands of a world of its own have a page of their own each, which a button of the
// first opens. The page of the islands shows the world the settings make (sim::preview_world),
// drawn in the background.
//
// One dialog for every kind of game: the endless game after the name and the banner, a scenario
// after its mission screen, and the multiplayer menu, where the host chooses and the others look
// at the host's choice. What is played (SetupScope) decides which items it shows. The page of the
// match ("A fight to the death", sim/match.hpp) seats the players in teams.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "endless_setup.hpp"

#include "annokit/core/result.hpp"

#include "o1602/sim/new_game.hpp"
#include "o1602/ui/form.hpp"
#include "o1602/ui/panel.hpp"

namespace o1602::app {

/// A player's slot on the page of the match, in the order of the slots (sim::match_seats).
struct SetupSlot {
    std::optional<sim::BannerId> banner;
    std::string name;  ///< empty: a computer, or nobody yet
    bool human = false;
    bool closable = false;      ///< the page may close the slot (sim::can_close; a lobby closes its own)
    bool closed = false;        ///< a slot the lobby closed
    std::uint8_t team = 0;      ///< the map's own (sim::Player::team)
    std::uint8_t ai_level = 0;  ///< the map's own (sim::Player::ai_level)
};
/// What the page of the match shows of a scenario: its players, and its map in small.
struct SetupMap {
    std::vector<SetupSlot> slots;
    std::optional<sim::WorldPreview> preview;
};

using MapReader = std::function<SetupMap(const std::filesystem::path& file)>;

class GameSettingsMenu {
public:
    enum class Result : std::uint8_t { None, Start, Back };
    /// What the button at the bottom right does.
    enum class Mode : std::uint8_t {
        Start,  ///< starts the game ("Spiel starten")
        Apply,  ///< takes the settings for a game being set up ("Übernehmen"); Result::Start
        View,   ///< the settings can only be looked at: no presets, no button but "Back"
    };

    /// Set when the preview being made is no longer wanted (the settings changed, the menu closes).
    using PreviewStop = std::shared_ptr<const std::atomic<bool>>;
    /// Makes the world of a setup for the preview, `level` the difficulty (0..3); called on a thread
    /// of its own, one call at a time. Once `stop` is set it may give up with ErrorCode::Cancelled
    /// (sim::WorldStart::stop).
    using PreviewMaker = std::function<annokit::core::Result<sim::WorldPreview>(const EndlessSetup& setup,
                                                                                std::uint8_t level, PreviewStop stop)>;
    /// Palette colours of the preview: one per sim::WorldPreview::Tile, then the ships' starts.
    using PreviewColours = std::array<std::uint8_t, sim::WorldPreview::kTiles + 1>;

    explicit GameSettingsMenu(ui::FormStyle style = {}) : m_form(style), m_font(style.font) {}
    ~GameSettingsMenu();
    GameSettingsMenu(const GameSettingsMenu&) = delete;
    GameSettingsMenu& operator=(const GameSettingsMenu&) = delete;

    /// A button held now may be let go elsewhere: forgotten without a click.
    void cancel_press() noexcept { m_form.cancel_press(); }
    void set_style(const ui::FormStyle& style) {
        m_form.set_style(style);
        m_font = style.font;
    }
    void set_scale(double scale) { m_form.set_scale(scale); }
    /// How much wider than the 1024 x 768 design the screen is, in design units: the dialog takes
    /// up to kMaxExtra of it, half on either side of the design, and its values get the room.
    void set_extra_width(std::int32_t extra) noexcept {
        m_extra = std::clamp(extra, 0, kMaxExtra) / 4 * 4;
        m_form.set_bounds({0, 0, ui::kDesignWidth + m_extra, ui::kDesignHeight});
    }
    static constexpr std::int32_t kMaxExtra = 480;
    void open(const EndlessSetup& setup, SetupScope scope = SetupScope::Endless, Mode mode = Mode::Start) {
        m_setup = setup;
        m_scope = scope;
        m_mode = scope == SetupScope::Savegame ? Mode::View : mode;
        m_page = Page::Settings;
        m_error.clear();
        m_reroll = true;
        m_tip_key.clear();
        m_map.reset();
        m_map_reader = {};
        if (scope == SetupScope::Scenario || scope == SetupScope::Savegame) {
            m_preview.reset();  // of another game's world
            m_preview_key.clear();
        }
    }
    /// The slots of the page of the match (after open()); without them it asks the reader the first
    /// time it opens, else has a new endless game's, with the human's banner of set_banner().
    void set_slots(std::vector<SetupSlot> slots) { m_map = SetupMap{std::move(slots), std::nullopt}; }
    /// Reads the chosen scenario's players and map (after open()).
    void set_map_reader(std::function<SetupMap()> reader) { m_map_reader = std::move(reader); }
    /// The human's banner in a new endless game.
    void set_banner(sim::BannerId banner) noexcept { m_banner = banner; }
    /// The banners' colours by id (a palette colour or ui::rgb_ink), and the names of the levels.
    void set_banner_colours(std::vector<std::int32_t> colours) { m_banner_colours = std::move(colours); }
    void set_level_names(std::vector<std::string> names) { m_level_names = std::move(names); }
    /// Whether "Another world" may draw a new world number (after open(); a lobby's world keeps
    /// the number the host chose for it).
    void allow_reroll(bool allowed) noexcept { m_reroll = allowed; }
    /// What makes the preview of the page of the islands; without one the page has none.
    void set_preview_maker(PreviewMaker maker) { m_maker = std::move(maker); }
    void set_preview_colours(const PreviewColours& colours) noexcept { m_colours = colours; }
    /// The difficulty the game is started with (the original's maps differ by it).
    void set_level(std::uint8_t level) noexcept { m_level = level; }
    /// Shows `text` in place of the hint: why the game did not start. A click on "Start" takes it
    /// away again.
    void set_error(std::string text) { m_error = std::move(text); }
    [[nodiscard]] const std::string& error() const noexcept { return m_error; }
    [[nodiscard]] const EndlessSetup& setup() const noexcept { return m_setup; }
    [[nodiscard]] SetupScope scope() const noexcept { return m_scope; }
    [[nodiscard]] Mode mode() const noexcept { return m_mode; }
    /// Whether the page of the victory conditions is open.
    [[nodiscard]] bool victory_page() const noexcept { return m_page == Page::Victory; }
    /// Whether the page of the original's bugs ("Original settings") is open.
    [[nodiscard]] bool bugs_page() const noexcept { return m_page == Page::Bugs; }
    /// Whether the page of the islands is open.
    [[nodiscard]] bool islands_page() const noexcept { return m_page == Page::Islands; }
    /// Whether the page of the disasters is open.
    [[nodiscard]] bool disasters_page() const noexcept { return m_page == Page::Disasters; }
    /// Whether the page of Open1602's balance changes is open.
    [[nodiscard]] bool balance_page() const noexcept { return m_page == Page::Balance; }
    /// Whether the page of the match is open.
    [[nodiscard]] bool match_page() const noexcept { return m_page == Page::Match; }
    /// The widgets as laid out last.
    [[nodiscard]] const ui::Form& form() const noexcept { return m_form; }
    /// The world of the preview, when it is made (for the tests: wait_preview() waits for it).
    [[nodiscard]] const std::optional<sim::WorldPreview>& preview() const noexcept { return m_preview; }
    void wait_preview();
    /// How long the mouse rests on a setting or a preset before its explanation shows (0 for the
    /// tests).
    void set_tooltip_delay(std::chrono::milliseconds delay) noexcept { m_tip_delay = delay; }
    /// The localisation key of the explanation shown at the last draw (the key of the setting's
    /// label with ".tip"), "" when none is shown.
    [[nodiscard]] const std::string& tooltip() const noexcept { return m_tip_shown; }
    /// Escape or a right click: from the victory conditions or the original's bugs back to the
    /// settings; true if it went there, false if the dialog itself is to close.
    bool back() noexcept;

    /// Everything to draw, relative to the 1024 x 768 design's top left.
    [[nodiscard]] std::vector<ui::DrawItem> draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts);
    Result mouse(std::int32_t x, std::int32_t y, bool down, ui::MouseButton button = ui::MouseButton::Left);

private:
    enum class Page : std::uint8_t { Settings, Victory, Bugs, Islands, Disasters, Balance, Match };
    /// A row of the preview's picture in one colour.
    struct Run {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t w = 0;
        std::uint8_t colour = 0;
    };
    /// What a setting or a preset is explained by: where the mouse rests on it, and its key.
    struct Tip {
        ui::Rect area;
        std::string key;
    };
    void layout();
    /// How far the dialog begins left of the design, pixels.
    [[nodiscard]] std::int32_t overhang() const noexcept;
    /// The explanation of what the mouse rests on, laid out over everything (after layout()).
    void layout_tooltip();
    void layout_preview(std::int32_t x, std::int32_t y);
    /// The page of the match: its settings, a row per slot, and the world in small.
    void layout_match();
    void open_match();
    /// A click on the page of the match; false for a widget of another page.
    bool click_match(ui::Form::Id id);
    /// The slots as the match has them now: with the banners chosen (m_setup.match_banners).
    [[nodiscard]] std::vector<SetupSlot> slots() const;
    /// How many sides the match has, without the closed slots.
    [[nodiscard]] std::size_t sides() const;
    /// Starts making the preview of the setup shown, if it is not the one made or being made;
    /// takes a finished one.
    void update_preview();
    void picture(const sim::WorldPreview& p);
    /// A preset with what the dialog does not decide (the players of a multiplayer game) kept.
    [[nodiscard]] EndlessSetup keep_decided(EndlessSetup preset) const;
    /// Open1602's defaults for this dialog.
    [[nodiscard]] EndlessSetup defaults() const;
    /// A new world number: any 64 bits, in a multiplayer game one the host can type (as its
    /// "world number" field takes).
    [[nodiscard]] std::uint64_t new_seed() const;

    ui::Form m_form;
    std::int32_t m_extra = 0;                ///< set_extra_width()
    std::int32_t m_font = 0;                 ///< the form's font slot
    const ui::Font* m_label_font = nullptr;  ///< of the last draw: the labels' column fits the longest
    EndlessSetup m_setup;
    SetupScope m_scope = SetupScope::Endless;
    Mode m_mode = Mode::Start;
    Page m_page = Page::Settings;
    std::string m_error;
    std::optional<SetupMap> m_map;  ///< set_slots(), or what m_map_reader read
    std::function<SetupMap()> m_map_reader;
    sim::BannerId m_banner = 0;
    std::vector<std::int32_t> m_banner_colours;
    std::vector<std::string> m_level_names;

    std::vector<Tip> m_tips;                                       ///< of the last layout
    std::optional<std::pair<std::int32_t, std::int32_t>> m_mouse;  ///< design units
    std::string m_tip_key;                                         ///< the tip under the mouse, "" for none
    std::chrono::steady_clock::time_point m_tip_since;             ///< since when the mouse rests on it
    std::chrono::milliseconds m_tip_delay{500};
    bool m_tip_dismissed = false;  ///< a click on it hides it until the mouse leaves it
    std::string m_tip_shown;

    PreviewMaker m_maker;
    PreviewColours m_colours{};
    std::uint8_t m_level = 0;
    bool m_reroll = true;
    std::string m_preview_key;  ///< the setup of the preview made or being made
    std::future<annokit::core::Result<sim::WorldPreview>> m_pending;
    std::shared_ptr<std::atomic<bool>> m_stop;  ///< of the preview being made
    std::optional<sim::WorldPreview> m_preview;
    std::string m_preview_error;
    std::vector<Run> m_runs;  ///< the picture, design units relative to its top left
    std::int32_t m_picture_w = 0;
    std::int32_t m_picture_h = 0;
};

}  // namespace o1602::app
