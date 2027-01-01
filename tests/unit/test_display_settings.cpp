// SPDX-License-Identifier: GPL-3.0-or-later
// How the game is shown (engine/app/menus/src/display_settings.hpp, display_menu.hpp): the display.*
// lines of settings.cfg, the window sizes and interface sizes offered, the window "Einstellungen".

#include <algorithm>
#include <string>

#include "../test_framework.hpp"
#include "app_settings.hpp"
#include "autosave.hpp"
#include "display_menu.hpp"
#include "display_settings.hpp"
#include "frame_pacer.hpp"

#include "o1602/ui/localization.hpp"
#include "o1602/ui/pointer_targets.hpp"

using namespace o1602;

TEST_CASE("display settings: written to settings.cfg and read back") {
    app::AppSettings s;
    s.display.fullscreen = true;
    s.display.window_width = 1600;
    s.display.window_height = 900;
    s.display.ui_scale = 150;
    s.display.free_zoom = false;
    s.display.smooth_zoom = false;
    s.display.vsync = false;
    s.display.edge_scroll = false;
    s.display.edge_speed = 175;
    s.display.grab_mouse = true;
    s.display.goods_trend = false;
    s.display.rival_wars = false;
    s.display.event_speed = app::EventSpeed::Attacks;
    s.display.offscreen_orders = false;
    s.display.plant_fields = true;
    s.display.unpaid_blueprints = true;
    s.display.click_roads = false;
    s.display.original_mouse = true;
    s.display.pad_mouse = true;
    s.display.quick_build = false;
    s.display.classic_graphics = true;
    s.display.day_night = true;
    s.display.seasons = true;
    s.display.show_date = false;
    s.display.precipitation = true;
    s.display.autosave_minutes = 30;
    const std::string text = app::write_settings(s);
    CHECK(text.find("display.window = 1600x900\n") != std::string::npos);
    CHECK(text.find("display.unit_orders = left\n") != std::string::npos);
    CHECK(text.find("display.graphics = classic\n") != std::string::npos);
    CHECK(text.find("display.event_speed = attacks\n") != std::string::npos);
    const app::AppSettings back = app::parse_settings(text, app::AppSettings{});
    CHECK(back.display == s.display);
    // The defaults: a window, the interface as large as fits, the free zoom drawn smooth.
    const app::AppSettings none = app::parse_settings("", app::AppSettings{});
    CHECK(!none.display.fullscreen);
    CHECK(none.display.window_width == 0);
    CHECK(none.display.ui_scale == 0);
    CHECK(none.display.free_zoom);
    CHECK(none.display.smooth_zoom);
    CHECK(none.display.vsync);
    CHECK(none.display.edge_scroll);  // as in the original
    CHECK(none.display.edge_speed == 100);
    CHECK(!none.display.grab_mouse);
    CHECK(none.display.goods_trend);
    CHECK(none.display.rival_wars);
    CHECK(none.display.event_speed == app::EventSpeed::Normal);  // back to 1x, as the original
    CHECK(none.display.offscreen_orders);                        // Open1602: answers from off screen too
    CHECK(!none.display.plant_fields);                           // the original plants no fields by itself
    CHECK(!none.display.click_roads.has_value());                // automatic: on with a controller
    CHECK(!app::click_roads_on(none.display, false));            // a drag, as in the original
    CHECK(app::click_roads_on(none.display, true));
    CHECK(!none.display.pad_mouse);
    CHECK(!none.display.original_mouse);    // Open1602: the right button gives the orders
    CHECK(none.display.quick_build);        // Open1602: the right button held opens the quick build menu
    CHECK(!none.display.classic_graphics);  // Open1602's look
    CHECK(!none.display.day_night);         // always day, as in the original
    CHECK(!none.display.seasons);           // always summer, as in the original
    CHECK(none.display.show_date);          // shown once the seasons are on
    CHECK(!none.display.precipitation);     // always dry, as in the original
    CHECK(none.display.autosave_minutes == app::kAutosaveDefault);
}

TEST_CASE("display settings: damaged lines keep what was there") {
    app::DisplaySettings d;
    CHECK(app::read_display_line(d, "click_roads", "on"));
    CHECK(d.click_roads == true);
    CHECK(!app::read_display_line(d, "click_roads", "sometimes"));
    CHECK(d.click_roads == true);
    CHECK(app::read_display_line(d, "click_roads", "auto"));
    CHECK(!d.click_roads.has_value());
    CHECK(!app::read_display_line(d, "window", "big"));
    CHECK(!app::read_display_line(d, "window", "1600x"));
    CHECK(!app::read_display_line(d, "fullscreen", "maybe"));
    CHECK(!app::read_display_line(d, "unknown", "on"));
    CHECK(!app::read_display_line(d, "graphics", "on"));
    CHECK(!app::read_display_line(d, "unit_orders", "middle"));
    CHECK(!app::read_display_line(d, "event_speed", "fast"));
    CHECK(d.event_speed == app::EventSpeed::Normal);
    CHECK(d == app::DisplaySettings{});
    CHECK(app::read_display_line(d, "window", "100x50"));  // kept within limits
    CHECK(d.window_width == 320);
    CHECK(d.window_height == 240);
    CHECK(app::read_display_line(d, "ui_scale", "30"));  // below half: automatic
    CHECK(d.ui_scale == 0);
    if (app::touch_controls()) {
        CHECK(app::read_display_line(d, "ui_scale", "-1"));
        CHECK(d.ui_scale == app::kFingerScale);
    }
    CHECK(app::read_display_line(d, "ui_scale", "900"));
    CHECK(d.ui_scale == 400);
}

TEST_CASE("display settings: the window sizes that fit the screen") {
    const auto all = app::window_sizes_for(0, 0);
    CHECK(all.size() == app::kWindowSizes.size());
    const auto hd = app::window_sizes_for(1920, 1040);  // a task bar takes 40 rows
    CHECK(!hd.empty());
    for (const app::WindowSize& s : hd) {
        CHECK(s.width <= 1920);
        CHECK(s.height <= 1040);
    }
    CHECK(app::window_sizes_for(800, 600).size() == 1);  // the smallest always
    // The next size: the following one in the list, a dragged size the next larger.
    CHECK(app::next_window_size(all, {1280, 720}) == (app::WindowSize{1280, 800}));
    CHECK(app::next_window_size(all, {1300, 900}) == (app::WindowSize{1600, 900}));
    CHECK(app::next_window_size(all, app::kWindowSizes.back()) == app::kWindowSizes.front());
    // The previous size: the one before in the list, a dragged size the next smaller.
    CHECK(app::previous_window_size(all, {1280, 800}) == (app::WindowSize{1280, 720}));
    CHECK(app::previous_window_size(all, {1300, 900}) == (app::WindowSize{1366, 768}));
    CHECK(app::previous_window_size(all, app::kWindowSizes.front()) == app::kWindowSizes.back());
    CHECK(app::previous_window_size(all, {200, 100}) == app::kWindowSizes.back());
    for (const app::WindowSize& s : all) {
        CHECK(app::previous_window_size(all, app::next_window_size(all, s)) == s);
    }
}

TEST_CASE("display settings: the interface's scale") {
    // Automatic: as large as the 1024 x 768 design fits.
    CHECK(app::ui_scale_for(0, 1024, 768, 1.0F) == 1.0);
    CHECK(app::ui_scale_for(0, 2560, 1440, 1.0F) == 1440.0 / 768.0);
    // A size: in percent of the desktop's scale, never larger than fits.
    CHECK(app::ui_scale_for(100, 2560, 1440, 1.0F) == 1.0);
    CHECK(app::ui_scale_for(100, 3840, 2160, 2.0F) == 2.0);
    CHECK(app::ui_scale_for(150, 1280, 800, 1.0F) == 800.0 / 768.0);
    CHECK(app::ui_scale_for(75, 1920, 1080, 1.0F) == 0.75);
    CHECK(app::next_ui_scale(0) == 75);
    // The size for fingers is offered only with their controls (O1602_TOUCH).
    const std::int32_t last = app::touch_controls() ? app::kFingerScale : 300;
    CHECK(app::next_ui_scale(last) == 0);
    CHECK(app::next_ui_scale(250) == 300);
    CHECK(app::next_ui_scale(300) == (app::touch_controls() ? app::kFingerScale : 0));
    // For fingers: larger than the whole panel fits, by the display's density, never narrower than the original's map.
    CHECK(app::ui_scale_for(app::kFingerScale, 2400, 1080, 2.625F) == 1080 / app::kFingerPanelH);
    CHECK(app::ui_scale_for(app::kFingerScale, 2400, 1080, 1.5F) == 1.5);
    CHECK(app::ui_scale_for(app::kFingerScale, 1600, 1200, 2.0F) == 1.5625);
    CHECK(app::ui_scale_for(app::kFingerScale, 2560, 1440, 1.0F) == 1440.0 / 768.0);
    CHECK(app::next_ui_scale(33) == 0);
    CHECK(app::previous_ui_scale(75) == 0);
    CHECK(app::previous_ui_scale(0) == last);
    CHECK(app::previous_ui_scale(last) == (app::touch_controls() ? 300 : 250));
    CHECK(app::previous_ui_scale(33) == last);
    for (const std::int32_t s : app::kUiScales) {
        CHECK(app::previous_ui_scale(app::next_ui_scale(s)) == s);
    }
}

TEST_CASE("display menu: each row chooses its next value") {
    ui::set_language(ui::kFallbackLanguage);
    app::DisplayModel model;
    model.window = {1280, 800};
    model.sizes = app::window_sizes_for(0, 0);
    using Item = app::DisplayMenu::Item;
    CHECK(app::DisplayMenu::value_text(model, Item::WindowSize) == "1280 \xd7 800");  // Windows-1252
    CHECK(app::DisplayMenu::choose_next(model, Item::WindowSize));
    CHECK(model.window == (app::WindowSize{1366, 768}));
    CHECK(model.settings.window_width == 1366);
    CHECK(app::DisplayMenu::choose_next(model, Item::Mode));
    CHECK(model.settings.fullscreen);
    CHECK(!app::DisplayMenu::choose_next(model, Item::WindowSize));  // full screen: the screen's size
    CHECK(app::DisplayMenu::value_text(model, Item::UiScale) == "as large as fits");
    CHECK(app::DisplayMenu::choose_next(model, Item::UiScale));
    CHECK(app::DisplayMenu::value_text(model, Item::UiScale) == "75 %");
    CHECK(app::DisplayMenu::choose_next(model, Item::Zoom));
    CHECK(!model.settings.free_zoom);
    CHECK(!app::DisplayMenu::choose_next(model, Item::ZoomDrawing));  // the original's levels: whole scales
    CHECK(app::DisplayMenu::choose_next(model, Item::Vsync));
    CHECK(!model.settings.vsync);
    CHECK(app::DisplayMenu::value_text(model, Item::EdgeSpeed) == "100 %");
    CHECK(app::DisplayMenu::choose_next(model, Item::EdgeSpeed));
    CHECK(model.settings.edge_speed == 125);
    CHECK(app::DisplayMenu::choose_previous(model, Item::EdgeSpeed));
    CHECK(app::DisplayMenu::choose_previous(model, Item::EdgeSpeed));
    CHECK(model.settings.edge_speed == 75);
    CHECK(app::DisplayMenu::value_text(model, Item::EdgeScroll) == "on");
    CHECK(app::DisplayMenu::choose_next(model, Item::EdgeScroll));
    CHECK(!model.settings.edge_scroll);
    CHECK(!app::DisplayMenu::choose_next(model, Item::EdgeSpeed));  // no edge scrolling: no speed
    CHECK(app::DisplayMenu::value_text(model, Item::GrabMouse) == "off");
    CHECK(app::DisplayMenu::choose_previous(model, Item::GrabMouse));
    CHECK(model.settings.grab_mouse);
    CHECK(app::DisplayMenu::value_text(model, Item::GoodsTrend) == "on");
    CHECK(app::DisplayMenu::choose_next(model, Item::GoodsTrend));
    CHECK(!model.settings.goods_trend);
    CHECK(app::DisplayMenu::choose_next(model, Item::RivalWars));
    CHECK(!model.settings.rival_wars);
    CHECK(app::DisplayMenu::value_text(model, Item::RivalWars) == "off");
    CHECK(app::DisplayMenu::value_text(model, Item::EventSpeed) == "Always (original)");
    CHECK(app::DisplayMenu::choose_next(model, Item::EventSpeed));
    CHECK(model.settings.event_speed == app::EventSpeed::Attacks);
    CHECK(app::DisplayMenu::value_text(model, Item::EventSpeed) == "Attacks only");
    CHECK(app::DisplayMenu::choose_previous(model, Item::EventSpeed));
    CHECK(app::DisplayMenu::choose_previous(model, Item::EventSpeed));
    CHECK(model.settings.event_speed == app::EventSpeed::Keep);
    CHECK(app::DisplayMenu::value_text(model, Item::EventSpeed) == "Keep the speed");
    CHECK(app::DisplayMenu::value_text(model, Item::PlantFields) == "off");
    CHECK(app::DisplayMenu::choose_next(model, Item::PlantFields));
    CHECK(model.settings.plant_fields);
    CHECK(app::DisplayMenu::value_text(model, Item::UnpaidBlueprints) == "off");
    CHECK(app::DisplayMenu::choose_next(model, Item::UnpaidBlueprints));
    CHECK(model.settings.unpaid_blueprints);
    CHECK(app::DisplayMenu::value_text(model, Item::Graphics) == "modern");
    CHECK(app::DisplayMenu::choose_next(model, Item::Graphics));
    CHECK(model.settings.classic_graphics);
    CHECK(app::DisplayMenu::value_text(model, Item::Graphics) == "as in the original");
    CHECK(app::DisplayMenu::value_text(model, Item::DayNight) == "off");
    CHECK(app::DisplayMenu::choose_next(model, Item::DayNight));
    CHECK(model.settings.day_night);
    CHECK(app::DisplayMenu::value_text(model, Item::Seasons) == "off");
    CHECK(!app::DisplayMenu::choose_next(model, Item::ShowDate));  // no seasons: no date
    CHECK(model.settings.show_date);
    CHECK(app::DisplayMenu::choose_next(model, Item::Seasons));
    CHECK(model.settings.seasons);
    CHECK(app::DisplayMenu::value_text(model, Item::ShowDate) == "on");
    CHECK(app::DisplayMenu::choose_next(model, Item::ShowDate));
    CHECK(!model.settings.show_date);
    CHECK(app::DisplayMenu::value_text(model, Item::ShowDate) == "off");
    CHECK(app::DisplayMenu::value_text(model, Item::Precipitation) == "off");
    CHECK(app::DisplayMenu::choose_next(model, Item::Precipitation));
    CHECK(model.settings.precipitation);
    // Roads with two clicks: automatic shows what counts now; a click makes it the player's choice.
    model.controller = true;
    CHECK(app::DisplayMenu::value_text(model, Item::ClickRoads) == "on");
    CHECK(app::DisplayMenu::choose_next(model, Item::ClickRoads));
    CHECK(model.settings.click_roads == false);
    CHECK(app::DisplayMenu::value_text(model, Item::ClickRoads) == "off");
    CHECK(app::DisplayMenu::value_text(model, Item::UnitOrders) == "right click (modern)");
    CHECK(app::DisplayMenu::choose_next(model, Item::UnitOrders));
    CHECK(model.settings.original_mouse);
    CHECK(app::DisplayMenu::value_text(model, Item::UnitOrders) == "left click (classic)");
    CHECK(app::DisplayMenu::value_text(model, Item::PadMouse) == "its own controls");
    CHECK(app::DisplayMenu::choose_next(model, Item::PadMouse));
    CHECK(model.settings.pad_mouse);
    CHECK(app::DisplayMenu::value_text(model, Item::PadMouse) == "as a mouse");
    CHECK(app::DisplayMenu::value_text(model, Item::QuickBuild) == "on");
    CHECK(app::DisplayMenu::choose_next(model, Item::QuickBuild));
    CHECK(!model.settings.quick_build);
    CHECK(app::DisplayMenu::value_text(model, Item::QuickBuild) == "off");
}

TEST_CASE("display menu: a click on a row changes it, the button closes the window") {
    ui::set_language(ui::kFallbackLanguage);
    using Item = app::DisplayMenu::Item;
    app::DisplayMenu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    model.window = {1280, 800};
    model.sizes = app::window_sizes_for(0, 0);
    (void)menu.draw(model, {});
    // The first row's button (the mode) on the right of the window.
    const std::int32_t x = app::DisplayMenu::kWidth - 60;
    const std::int32_t y = app::DisplayMenu::kRowY + 15;
    CHECK(menu.mouse(x, y, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(x, y, false, model) == app::DisplayMenu::Result::Changed);
    CHECK(model.settings.fullscreen);
    CHECK(app::DisplayMenu::choose_next(model, Item::Mode));  // back to the window
    // A right click on the window's size takes the previous one.
    const std::int32_t size_y = app::DisplayMenu::kRowY + app::DisplayMenu::kRowH + 12;
    CHECK(menu.mouse(x, size_y, true, model, ui::MouseButton::Right) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(x, size_y, false, model, ui::MouseButton::Right) == app::DisplayMenu::Result::Changed);
    CHECK(model.window == (app::WindowSize{1280, 720}));
    CHECK(model.settings.window_width == 1280);
    CHECK(model.settings.window_height == 720);
    CHECK(app::DisplayMenu::choose_previous(model, Item::UiScale));
    CHECK(model.settings.ui_scale == (app::touch_controls() ? app::kFingerScale : 300));
    const std::int32_t cx = app::DisplayMenu::kWidth - 24 - 90;
    const std::int32_t cy = app::DisplayMenu::kHeight - 34;
    CHECK(menu.mouse(cx, cy, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(cx, cy, false, model) == app::DisplayMenu::Result::Close);
    // The button at the bottom left opens the keys.
    CHECK(menu.mouse(100, cy, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(100, cy, false, model) == app::DisplayMenu::Result::Keys);
}

TEST_CASE("display menu: the rows on five tabs, a click or Tab turns to another") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    using Item = Menu::Item;
    using Page = Menu::Page;
    // Every tab has rows, each row its own place on its tab.
    std::array<std::int32_t, Menu::kPages> rows{};
    for (std::size_t i = 0; i < Menu::kItems; ++i) {
        const auto item = static_cast<Item>(i);
        CHECK(Menu::row_of(item) == rows[static_cast<std::size_t>(Menu::page_of(item))]++);
    }
    for (const std::int32_t n : rows) {
        CHECK(n > 0);
    }
    CHECK(Menu::page_of(Item::Mode) == Page::Screen);
    CHECK(Menu::page_of(Item::EdgeScroll) == Page::Controls);
    CHECK(Menu::page_of(Item::Seasons) == Page::World);
    CHECK(Menu::page_of(Item::Autosave) == Page::Game);
    Menu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    model.window = {1280, 800};
    model.sizes = app::window_sizes_for(0, 0);
    CHECK(menu.page() == Page::Screen);
    (void)menu.draw(model, {});
    // The last tab, at the top right.
    const std::int32_t tab_x = Menu::kWidth - 60;
    const std::int32_t tab_y = 70;
    CHECK(menu.mouse(tab_x, tab_y, true, model) == Menu::Result::None);
    CHECK(menu.mouse(tab_x, tab_y, false, model) == Menu::Result::None);
    CHECK(menu.page() == Page::Game);
    CHECK(model.settings == app::DisplaySettings{});  // only the tab changed
    // Its first row is the goods' trend, not the mode.
    const std::int32_t x = Menu::kWidth - 60;
    const std::int32_t y = Menu::kRowY + 15;
    CHECK(menu.mouse(x, y, true, model) == Menu::Result::None);
    CHECK(menu.mouse(x, y, false, model) == Menu::Result::Changed);
    CHECK(!model.settings.fullscreen);
    CHECK(model.settings.goods_trend != app::DisplaySettings{}.goods_trend);
    menu.turn_page(1);
    CHECK(menu.page() == Page::Screen);  // round
    menu.turn_page(-1);
    CHECK(menu.page() == Page::Game);
}

TEST_CASE("display settings: edge scrolling's speed in steps of 25 %") {
    CHECK(app::edge_speed_at(0.0) == app::kEdgeSpeedMin);
    CHECK(app::edge_speed_at(1.0) == app::kEdgeSpeedMax);
    CHECK(app::edge_speed_at(-3.0) == app::kEdgeSpeedMin);
    CHECK(app::edge_speed_at(7.0) == app::kEdgeSpeedMax);
    for (std::int32_t s = app::kEdgeSpeedMin; s <= app::kEdgeSpeedMax; s += app::kEdgeSpeedStep) {
        CHECK(app::edge_speed_at(app::edge_speed_position(s)) == s);
    }
    app::DisplaySettings d;
    CHECK(app::read_display_line(d, "edge_speed", "110"));  // the nearest step
    CHECK(d.edge_speed == 100);
    CHECK(app::read_display_line(d, "edge_speed", "1000"));  // kept within limits
    CHECK(d.edge_speed == app::kEdgeSpeedMax);
    CHECK(!app::read_display_line(d, "edge_speed", "fast"));
    CHECK(d.edge_speed == app::kEdgeSpeedMax);
}

TEST_CASE("display menu: the slider of edge scrolling's speed follows the mouse") {
    ui::set_language(ui::kFallbackLanguage);
    using Item = app::DisplayMenu::Item;
    app::DisplayMenu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    model.window = {1280, 800};
    model.sizes = app::window_sizes_for(0, 0);
    menu.set_page(app::DisplayMenu::page_of(Item::EdgeSpeed));
    (void)menu.draw(model, {});
    // The slider's row; it runs from the value column's left edge.
    const std::int32_t y =
        app::DisplayMenu::kRowY + app::DisplayMenu::row_of(Item::EdgeSpeed) * app::DisplayMenu::kRowH + 12;
    const std::int32_t left = app::DisplayMenu::kValueX;
    CHECK(menu.mouse(left + 2, y, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(left + 400, y, true, model) == app::DisplayMenu::Result::None);  // dragged past the end
    CHECK(model.settings.edge_speed == 100);                                          // only on letting go
    CHECK(menu.mouse(left + 400, y + 80, false, model) == app::DisplayMenu::Result::Changed);
    CHECK(model.settings.edge_speed == app::kEdgeSpeedMax);
    CHECK(menu.mouse(left, y, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(left, y, false, model) == app::DisplayMenu::Result::Changed);
    CHECK(model.settings.edge_speed == app::kEdgeSpeedMin);
    // Off without edge scrolling.
    model.settings.edge_scroll = false;
    (void)menu.draw(model, {});
    CHECK(menu.mouse(left + 100, y, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(left + 100, y, false, model) == app::DisplayMenu::Result::None);
    CHECK(model.settings.edge_speed == app::kEdgeSpeedMin);
}

TEST_CASE("display menu: the tab Sound switches music and effects and sets their volumes") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    using Item = Menu::Item;
    using Result = Menu::Result;
    Menu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    menu.set_page(Menu::Page::Sound);
    const auto row_y = [](Item item) { return Menu::kRowY + Menu::row_of(item) * Menu::kRowH + 12; };
    const std::int32_t left = Menu::kValueX;
    CHECK(Menu::page_of(Item::EffectVolume) == Menu::Page::Sound);
    CHECK(Menu::value_text(model, Item::MusicVolume) == "75 %");  // -1000 of -4000
    CHECK(Menu::value_text(model, Item::EffectVolume) == "100 %");
    // Heard while the slider is dragged, once per value, and kept when it is let go.
    const std::int32_t music_y = row_y(Item::MusicVolume);
    CHECK(menu.mouse(left, music_y, true, model) == Result::AudioHeld);
    CHECK(model.audio.music_volume == audio::kMinVolume);
    CHECK(menu.mouse(left, music_y, true, model) == Result::None);
    CHECK(menu.mouse(left + 400, music_y, true, model) == Result::AudioHeld);
    CHECK(model.audio.music_volume == 0);
    CHECK(menu.mouse(left + 400, music_y, false, model) == Result::Audio);
    CHECK(model.audio.music_volume == 0);
    CHECK(Menu::value_text(model, Item::MusicVolume) == "100 %");
    const std::int32_t effects_y = row_y(Item::EffectVolume);
    CHECK(menu.mouse(left, effects_y, true, model) == Result::AudioHeld);
    CHECK(menu.mouse(left, effects_y, false, model) == Result::EffectVolume);
    CHECK(model.audio.effect_volume == audio::kMinVolume);
    CHECK(model.audio.music_volume == 0);
    // Switched off: its volume cannot be changed.
    CHECK(menu.mouse(left + 20, row_y(Item::Music), true, model) == Result::None);
    CHECK(menu.mouse(left + 20, row_y(Item::Music), false, model) == Result::Audio);
    CHECK(!model.audio.music);
    CHECK(menu.mouse(left, music_y, true, model) == Result::None);
    CHECK(menu.mouse(left, music_y, false, model) == Result::None);
    CHECK(model.audio.music_volume == 0);
    CHECK(Menu::choose_previous(model, Item::MusicVolume));
    CHECK(Menu::value_text(model, Item::MusicVolume) == "95 %");
    CHECK(!Menu::choose_previous(model, Item::EffectVolume));  // already the quietest
    CHECK(model.settings == app::DisplaySettings{});
}

TEST_CASE("display menu: the controller moves a volume in even steps") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    using Item = Menu::Item;
    for (const double scale : {0.78, 1.0, 1.25, 1.4, 1.875, 2.8}) {
        Menu menu;
        menu.set_scale(scale);
        app::DisplayModel model;
        model.audio.music_volume = -720;  // 82 %
        menu.set_page(Menu::Page::Sound);
        const auto y =
            static_cast<std::int32_t>((Menu::kRowY + Menu::row_of(Item::MusicVolume) * Menu::kRowH + 12) * scale);
        for (const bool more : {false, true}) {
            for (std::int32_t step = more ? 1 : 16; more ? step <= 20 : step >= 0; step += more ? 1 : -1) {
                (void)menu.draw(model, {});
                ui::begin_pointer_targets(0, 0);
                (void)menu.mouse(0, 0, false, model);
                const auto knob = std::ranges::find_if(ui::pointer_targets(), [&](const ui::Rect& r) {
                    return r.y <= y && y < r.y + r.h && r.x >= static_cast<std::int32_t>(Menu::kValueX * scale) - 1;
                });
                REQUIRE(knob != ui::pointer_targets().end());
                const std::pair from{knob->x + knob->w / 2, knob->y + knob->h / 2};
                const auto to = ui::pointer_step_at(from.first, from.second, more);
                REQUIRE(to);
                (void)menu.mouse(from.first, from.second, true, model);
                (void)menu.mouse(to->first, to->second, true, model);
                (void)menu.mouse(to->first, to->second, false, model);
                CHECK(Menu::value_text(model, Item::MusicVolume) == std::to_string(step * 5) + " %");
            }
        }
    }
    ui::begin_pointer_targets(0, 0);
}

TEST_CASE("display settings: the autosave intervals offered") {
    ui::set_language(ui::kFallbackLanguage);
    app::DisplaySettings d;
    CHECK(app::read_display_line(d, "autosave", "off"));
    CHECK(d.autosave_minutes == 0);
    CHECK(app::read_display_line(d, "autosave", "60"));
    CHECK(d.autosave_minutes == 60);
    CHECK(app::read_display_line(d, "autosave", "12"));  // the nearest offered
    CHECK(d.autosave_minutes == 10);
    CHECK(app::read_display_line(d, "autosave", "500"));  // kept within limits
    CHECK(d.autosave_minutes == 60);
    CHECK(!app::read_display_line(d, "autosave", "often"));
    CHECK(d.autosave_minutes == 60);
    d.autosave_minutes = 0;
    CHECK(app::write_display(d).find("display.autosave = off\n") != std::string::npos);
    // The slider: each step on its own place, the ends at the ends.
    for (const std::int32_t m : app::kAutosaveMinutes) {
        CHECK(app::autosave_at(app::autosave_position(m)) == m);
    }
    CHECK(app::autosave_at(0.0) == 0);
    CHECK(app::autosave_at(1.0) == 60);
    CHECK(app::autosave_at(-1.0) == 0);
    CHECK(app::autosave_position(0) == 0.0);
    CHECK(app::autosave_position(60) == 1.0);
    CHECK(app::next_autosave(0, true) == 5);
    CHECK(app::next_autosave(30, true) == 60);
    CHECK(app::next_autosave(60, true) == 60);
    CHECK(app::next_autosave(5, false) == 0);
    CHECK(app::next_autosave(0, false) == 0);
    // The window's row.
    app::DisplayModel model;
    using Item = app::DisplayMenu::Item;
    CHECK(app::DisplayMenu::value_text(model, Item::Autosave) == "10 min");
    CHECK(app::DisplayMenu::choose_next(model, Item::Autosave));
    CHECK(model.settings.autosave_minutes == 15);
    model.settings.autosave_minutes = 5;
    CHECK(app::DisplayMenu::choose_previous(model, Item::Autosave));
    CHECK(app::DisplayMenu::value_text(model, Item::Autosave) == "off");
    CHECK(!app::DisplayMenu::choose_previous(model, Item::Autosave));  // already off
}

TEST_CASE("autosave: every so many minutes of game time") {
    constexpr std::uint64_t kMinute = 60'000;
    app::AutosaveTimer t;
    t.restart(0);
    CHECK(!t.due(0, 5));
    CHECK(!t.due(5 * kMinute - 1, 5));
    CHECK(t.due(5 * kMinute, 5));
    CHECK(!t.due(5 * kMinute + 100, 5));  // once per interval
    CHECK(!t.due(10 * kMinute - 1, 5));
    CHECK(t.due(10 * kMinute + 50, 5));
    // Off: never.
    CHECK(!t.due(100 * kMinute, 0));
    CHECK(!t.due(200 * kMinute, 0));
    // Switched on again: it counts from then, not from the last save.
    CHECK(!t.due(200 * kMinute, 10));
    CHECK(!t.due(209 * kMinute, 10));
    CHECK(t.due(210 * kMinute, 10));
    // A loaded game counts from its own time.
    t.restart(3 * kMinute);
    CHECK(!t.due(12 * kMinute, 10));
    CHECK(t.due(13 * kMinute, 10));
    // A game whose time went back (another came without restart): counts from there.
    CHECK(!t.due(1 * kMinute, 10));
    CHECK(!t.due(10 * kMinute, 10));
    CHECK(t.due(11 * kMinute, 10));
}

TEST_CASE("display menu: the autosave slider stops on the intervals offered") {
    ui::set_language(ui::kFallbackLanguage);
    using Item = app::DisplayMenu::Item;
    app::DisplayMenu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    model.window = {1280, 800};
    model.sizes = app::window_sizes_for(0, 0);
    menu.set_page(app::DisplayMenu::page_of(Item::Autosave));
    (void)menu.draw(model, {});
    const std::int32_t y =
        app::DisplayMenu::kRowY + app::DisplayMenu::row_of(Item::Autosave) * app::DisplayMenu::kRowH + 12;
    const std::int32_t left = app::DisplayMenu::kValueX;
    CHECK(menu.mouse(left, y, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(left, y, false, model) == app::DisplayMenu::Result::Changed);
    CHECK(model.settings.autosave_minutes == 0);
    CHECK(menu.mouse(left + 2, y, true, model) == app::DisplayMenu::Result::None);
    CHECK(menu.mouse(left + 400, y, true, model) == app::DisplayMenu::Result::None);  // dragged past the end
    CHECK(menu.mouse(left + 400, y, false, model) == app::DisplayMenu::Result::Changed);
    CHECK(model.settings.autosave_minutes == 60);
}

TEST_CASE("display menu: over a game the row of save, load and quit") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    Menu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    model.window = {1280, 800};
    model.sizes = app::window_sizes_for(0, 0);
    CHECK(Menu::height(model) == Menu::kHeight);  // the main menu's: no row
    model.in_game = true;
    CHECK(Menu::height(model) == Menu::kHeight + Menu::kGameRowH);
    (void)menu.draw(model, {});
    const auto click = [&](std::int32_t x, std::int32_t y) {
        CHECK(menu.mouse(x, y, true, model) == Menu::Result::None);
        return menu.mouse(x, y, false, model);
    };
    const std::int32_t row = Menu::height(model) - 54 - Menu::kGameRowH + 20;
    CHECK(click(100, row) == Menu::Result::Save);
    CHECK(click(Menu::kWidth / 2, row) == Menu::Result::Load);
    CHECK(click(Menu::kWidth - 100, row) == Menu::Result::Quit);
    // Held, it offers the other ways to quit, as long as the mouse stays on it.
    CHECK(menu.mouse(Menu::kWidth - 100, row, true, model) == Menu::Result::None);
    CHECK(menu.holding_quit());
    CHECK(menu.mouse(100, row, true, model) == Menu::Result::None);
    CHECK(!menu.holding_quit());
    menu.cancel_press();
    CHECK(menu.mouse(Menu::kWidth - 100, row, false, model) == Menu::Result::None);
    // The bottom row moved down with the window.
    const std::int32_t bottom = Menu::height(model) - 34;
    CHECK(click(Menu::kWidth - 24 - 90, bottom) == Menu::Result::Close);
    CHECK(click(100, bottom) == Menu::Result::Keys);
    // A multiplayer game loads no other game.
    model.multiplayer = true;
    CHECK(click(Menu::kWidth / 2, row) == Menu::Result::None);
    CHECK(click(100, row) == Menu::Result::Save);
}

TEST_CASE("display menu: opened again, no button stays highlighted") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    ui::FormStyle style;
    style.hover = 200;  // its own colour (by default all grounds are alike)
    Menu menu(style);
    menu.set_scale(1.0);
    app::DisplayModel model;
    model.in_game = true;
    const std::int32_t row = Menu::height(model) - 54 - Menu::kGameRowH + 20;
    const auto hover_fills = [&] {
        std::size_t n = 0;
        for (const ui::DrawItem& item : menu.draw(model, {})) {
            n += item.kind == ui::DrawItem::Kind::Fill && item.colour == style.hover ? 1 : 0;
        }
        return n;
    };
    const std::size_t resting = hover_fills();
    (void)menu.mouse(100, row, false, model);  // the mouse moves onto "Save game"
    CHECK(hover_fills() > resting);
    menu.opened();
    CHECK(hover_fills() == resting);
}

TEST_CASE("display menu: the rows of the installation and the language") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    using Item = Menu::Item;
    Menu menu;
    menu.set_scale(1.0);
    menu.set_page(Menu::Page::Game);
    app::DisplayModel model;
    model.game_folder = "/games/Anno 1602/";
    model.language = "de";
    model.languages = {"de", "en"};
    model.installation_changeable = true;
    CHECK(Menu::value_text(model, Item::GameFolder) == "Anno 1602");
    CHECK(Menu::value_text(model, Item::Language) == "Deutsch");
    CHECK(Menu::language_name("xx") == "xx");  // no texts in it: its code
    const auto click = [&](Item item) {
        const std::int32_t y = Menu::kRowY + Menu::row_of(item) * Menu::kRowH + 12;
        (void)menu.mouse(Menu::kValueX + 20, y, true, model);
        return menu.mouse(Menu::kValueX + 20, y, false, model);
    };
    CHECK(click(Item::GameFolder) == Menu::Result::GameFolder);
    CHECK(click(Item::Language) == Menu::Result::Language);
    // Below the rows the whole path, or the end of one too long for the line (9 units a letter here).
    const auto shows = [&](const std::string& text) {
        const auto items = menu.draw(model, {});
        return std::any_of(items.begin(), items.end(), [&](const ui::DrawItem& d) { return d.text == text; });
    };
    CHECK(shows("Anno 1602 folder: /games/Anno 1602/"));
    model.game_folder = "/home/somebody/Games/Prefixes/default/Program Files (x86)/games/Anno 1602 - History Edition";
    CHECK(shows("Anno 1602 folder: .../games/Anno 1602 - History Edition"));
    model.languages.clear();  // the only language of the installation
    CHECK(click(Item::Language) == Menu::Result::None);
    model.folder_fixed = true;  // --game-dir
    CHECK(click(Item::GameFolder) == Menu::Result::None);
    model.folder_fixed = false;
    model.languages = {"de", "en"};
    model.installation_changeable = false;  // in a game
    CHECK(click(Item::GameFolder) == Menu::Result::None);
    CHECK(click(Item::Language) == Menu::Result::None);
}

TEST_CASE("display menu: the introduction for fingers stands in the window's place") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    Menu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    const auto click = [&](std::int32_t x) {
        (void)menu.mouse(x, Menu::kHeight - 34, true, model);
        return menu.mouse(x, Menu::kHeight - 34, false, model);
    };
    constexpr std::int32_t kGuideX = 24 + 222 + 100;
    constexpr std::int32_t kCloseX = Menu::kWidth - 24 - 90;
    CHECK(click(kGuideX) == Menu::Result::None);
    CHECK(!menu.guide_shown());  // no button for the mouse
    ui::set_steppers(true);
    CHECK(click(kGuideX) == Menu::Result::None);
    CHECK(menu.guide_shown());
    CHECK(click(kCloseX) == Menu::Result::None);  // back to the settings
    CHECK(!menu.guide_shown());
    menu.show_guide(true);
    CHECK(click(kCloseX) == Menu::Result::Close);
    CHECK(!menu.guide_shown());
    ui::set_steppers(false);
    // Shown once: only then the file says so.
    app::DisplaySettings s;
    CHECK(app::read_display_line(s, "touch_guide", "on"));
    CHECK(s.touch_guide);
}

TEST_CASE("display menu: every tab opens its page, with the mouse and with fingers, also in a game") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    constexpr auto kPages = static_cast<std::int32_t>(Menu::kPages);
    constexpr std::int32_t kTabW = (Menu::kWidth - 2 * 24 + 8) / kPages;  // with the gap
    for (const bool fingers : {false, true}) {
        for (const bool in_game : {false, true}) {
            ui::set_steppers(fingers);
            Menu menu;
            menu.set_scale(1.0);
            app::DisplayModel model;
            model.in_game = in_game;
            for (const std::int32_t p : {1, 0, 2, 3, 4, 1, 0}) {
                const std::int32_t x = 24 + p * kTabW + kTabW / 2;
                (void)menu.mouse(x, 58 + 18, true, model);
                CHECK(menu.mouse(x, 58 + 18, false, model) == Menu::Result::None);
                CHECK(static_cast<std::int32_t>(menu.page()) == p);
                CHECK(!menu.guide_shown());
            }
        }
    }
    ui::set_steppers(false);
}

TEST_CASE("display menu: a phone's rows for the battery and the savegames") {
    ui::set_language(ui::kFallbackLanguage);
    using Menu = app::DisplayMenu;
    using Item = Menu::Item;
    Menu menu;
    menu.set_scale(1.0);
    app::DisplayModel model;
    const auto click = [&](Item item) {
        const std::int32_t y = Menu::kRowY + Menu::row_of(item) * Menu::kRowH + 12;
        (void)menu.mouse(Menu::kValueX + 20, y, true, model);
        return menu.mouse(Menu::kValueX + 20, y, false, model);
    };
    model.handheld = false;
    model.folder_fixed = true;
    CHECK(click(Item::BatterySaver) == Menu::Result::None);
    model.handheld = true;
    CHECK(model.settings.battery_saver == app::BatterySaver::Low);
    CHECK(click(Item::BatterySaver) == Menu::Result::Changed);
    CHECK(model.settings.battery_saver == app::BatterySaver::On);
    CHECK(Menu::choose_previous(model, Item::BatterySaver));
    CHECK(model.settings.battery_saver == app::BatterySaver::Low);
    CHECK(Menu::choose_previous(model, Item::BatterySaver));
    CHECK(model.settings.battery_saver == app::BatterySaver::Off);
    menu.set_page(Menu::Page::Game);
    CHECK(click(Item::GameFolder) == Menu::Result::Savegames);

    app::DisplaySettings s;
    CHECK(app::read_display_line(s, "battery_saver", "on"));
    CHECK(s.battery_saver == app::BatterySaver::On);
    CHECK(app::read_display_line(s, "battery_saver", "off"));
    CHECK(s.battery_saver == app::BatterySaver::Off);
    CHECK(app::read_display_line(s, "battery_saver", "low"));
    CHECK(s.battery_saver == app::BatterySaver::Low);
    CHECK(!app::read_display_line(s, "battery_saver", "maybe"));
}

TEST_CASE("frame pacer: a fixed beat that a slow frame starts anew") {
    constexpr std::uint64_t kMs = 1'000'000;
    app::FramePacer pacer;
    CHECK(pacer.wait_ns(1000 * kMs, 0) == 0);
    CHECK(pacer.wait_ns(1000 * kMs, 50) == 0);  // the beat begins
    CHECK(pacer.wait_ns(1005 * kMs, 50) == 15 * kMs);
    CHECK(pacer.wait_ns(1022 * kMs, 50) == 18 * kMs);  // woken late: the next comes sooner
    CHECK(pacer.wait_ns(1100 * kMs, 50) == 0);
    CHECK(pacer.wait_ns(1110 * kMs, 50) == 10 * kMs);
}
