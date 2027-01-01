// SPDX-License-Identifier: GPL-3.0-or-later
//
// The window "Einstellungen" (display) over the map, Open1602's own: window or full screen, the window's
// size, the interface's size, the zoom and how it draws, vertical sync, the sound and the game's own
// choices, on five tabs. Opened from the settings of the side panel, and in the main menu by its
// button "Settings" (the History Edition's "Options"); each row is a button with its value, a left
// click chooses the next one, a right click the previous one. The window only edits a DisplayModel;
// the viewer applies what changed.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "display_settings.hpp"

#include "o1602/audio/game_audio.hpp"
#include "o1602/ui/form.hpp"

namespace o1602::app {

struct DisplayModel {
    DisplaySettings settings;
    audio::AudioSettings audio;            ///< the tab "Sound": music and effects, their volumes
    WindowSize window;                     ///< the window's size now (window coordinates)
    std::vector<WindowSize> sizes;         ///< the sizes offered (window_sizes_for)
    bool controller = false;               ///< a controller or a handheld: roads with two clicks unless chosen
    bool handheld = kHandheld;             ///< a phone: the row of the battery, and savegames for the folder
    bool in_game = false;                  ///< over a game (not the main menu or the editor): save, load and quit
    bool multiplayer = false;              ///< in a multiplayer game no game is loaded
    bool quick_quit = false;               ///< OptionsModel::quick_quit
    std::string game_folder;               ///< the installation played with (UTF-8)
    bool folder_fixed = false;             ///< named by --game-dir or ANNO1602_DIR: not to be changed here
    std::string language;                  ///< of Open1602's texts ("de")
    std::vector<std::string> languages;    ///< those the installation offers instead; none: a fixed one
    bool installation_changeable = false;  ///< in the main menu alone: a change starts Open1602 again
};

class DisplayMenu {
public:
    /// Keys: the button "Tastenbelegung" opens the window of the keys (keys_menu.hpp). Save, Load,
    /// Quit: the buttons of a game (DisplayModel::in_game). AudioHeld: a volume slider moves
    /// (DisplayModel::audio is heard, not yet saved); Audio, EffectVolume: DisplayModel::audio
    /// changed for good, the latter by letting go of the effects' slider (time for a test sound).
    /// GameFolder, Language: the row was clicked, the viewer asks for the new one. Savegames: a
    /// phone's row in the folder's place (which is fixed there), to export and import them.
    enum class Result : std::uint8_t {
        None,
        Changed,
        Close,
        Keys,
        Save,
        Load,
        Quit,
        AudioHeld,
        Audio,
        EffectVolume,
        GameFolder,
        Language,
        Savegames
    };
    /// The tabs, left to right.
    enum class Page : std::uint8_t { Screen, Sound, Controls, World, Game };
    static constexpr std::size_t kPages = 5;
    /// The rows; on each tab in this order (page_of).
    enum class Item : std::uint8_t {
        Mode,
        WindowSize,
        UiScale,
        Zoom,
        ZoomDrawing,
        Vsync,
        UnitOrders,
        EdgeScroll,
        EdgeSpeed,
        GrabMouse,
        GoodsTrend,
        RivalWars,
        EventSpeed,
        OffscreenOrders,
        PlantFields,
        UnpaidBlueprints,
        ClickRoads,
        QuickBuild,
        Graphics,
        DayNight,
        Seasons,
        ShowDate,
        Precipitation,
        Autosave,
        Music,
        MusicVolume,
        Effects,
        EffectVolume,
        GameFolder,
        Language,
        PadMouse,
        BatterySaver  ///< only with DisplayModel::handheld
    };
    static constexpr std::size_t kItems = 32;
    /// The window's size in design units (it is centred over the map).
    static constexpr std::int32_t kWidth = 680;
    static constexpr std::int32_t kHeight = 536;  // the hint below the rows has up to three lines
    /// Over a game the row of save, load and quit makes the window this much higher.
    static constexpr std::int32_t kGameRowH = 48;
    [[nodiscard]] static constexpr std::int32_t height(const DisplayModel& model) noexcept {
        return model.in_game ? kHeight + kGameRowH : kHeight;
    }
    /// The rows' place on their tab: the top of the first, each this high; the values' left edge.
    static constexpr std::int32_t kRowY = 118;
    static constexpr std::int32_t kRowH = 30;
    static constexpr std::int32_t kValueX = kWidth - 40 - 280;

    explicit DisplayMenu(ui::FormStyle style = {}) : m_form(style) {}

    void set_style(const ui::FormStyle& style) { m_form.set_style(style); }
    /// A button held now may be let go elsewhere: forgotten without a click.
    void cancel_press() noexcept { m_form.cancel_press(); }
    /// "Spiel beenden" is held down with the mouse on it (HoldPress).
    [[nodiscard]] bool holding_quit() const noexcept;
    void set_scale(double scale) { m_form.set_scale(scale); }
    [[nodiscard]] double scale() const noexcept { return m_form.scale(); }
    /// The window opens again: the button the mouse was on when it closed is no longer highlighted.
    void opened() noexcept {
        m_form.forget_mouse();
        m_guide = Guide::Closed;
    }
    /// The introduction to the fingers' gestures in the window's place: by itself (`alone`), closing it
    /// closes the window, else the settings are back (its button there shows with ui::steppers()).
    void show_guide(bool alone) noexcept { m_guide = alone ? Guide::Alone : Guide::Open; }
    [[nodiscard]] bool guide_shown() const noexcept { return m_guide != Guide::Closed; }
    /// One step back from it to the settings; false if there is none.
    bool close_guide() noexcept { return std::exchange(m_guide, Guide::Closed) == Guide::Open; }

    /// Everything to draw, relative to the window's top left.
    [[nodiscard]] std::vector<ui::DrawItem> draw(const DisplayModel& model,
                                                 const std::array<const ui::Font*, ui::kFontSlots>& fonts);
    /// The mouse in pixels relative to the window's top left; a click changes `model`.
    Result mouse(std::int32_t x, std::int32_t y, bool down, DisplayModel& model,
                 ui::MouseButton button = ui::MouseButton::Left);

    /// The tab shown; Tab and Shift+Tab turn to the next or the previous one.
    [[nodiscard]] Page page() const noexcept { return m_page; }
    void set_page(Page page) noexcept { m_page = page; }
    void turn_page(std::int32_t delta) noexcept {
        constexpr auto n = static_cast<std::int32_t>(kPages);
        m_page = static_cast<Page>(((static_cast<std::int32_t>(m_page) + delta) % n + n) % n);
    }
    /// The tab a row is on, and its place there from the top (0 the first).
    [[nodiscard]] static Page page_of(Item item);
    [[nodiscard]] static std::int32_t row_of(Item item);

    /// A language's own name for itself ("Deutsch"), or its code where Open1602 has no texts in it.
    [[nodiscard]] static std::string language_name(std::string_view code);
    /// The text of a row's value (for the buttons and the tests).
    [[nodiscard]] static std::string value_text(const DisplayModel& model, Item item);
    /// What a left click on a row does to the model; false if the row cannot be changed now.
    static bool choose_next(DisplayModel& model, Item item) { return choose(model, item, true); }
    /// What a right click does: the previous value.
    static bool choose_previous(DisplayModel& model, Item item) { return choose(model, item, false); }

private:
    static bool choose(DisplayModel& model, Item item, bool forward);
    /// `font`: the form's, to fit the installation's path; the mouse does without.
    void layout(const DisplayModel& model, const ui::Font* font = nullptr);

    void layout_guide(std::int32_t height);

    enum class Guide : std::uint8_t { Closed, Open, Alone };
    ui::Form m_form;
    Guide m_guide = Guide::Closed;
    Page m_page = Page::Screen;
};

}  // namespace o1602::app
