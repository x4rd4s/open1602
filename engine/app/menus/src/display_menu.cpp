// SPDX-License-Identifier: GPL-3.0-or-later
#include "display_menu.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>

#include "annokit/core/file.hpp"

#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

using Id = ui::Form::Id;
using Tone = ui::Form::Tone;
using ui::Align;
using ui::Rect;

constexpr Id kItem = 1;     // + Item (fewer than 99 rows)
constexpr Id kClose = 100;  // after the rows
constexpr Id kKeysButton = 101;
constexpr Id kSaveButton = 102;
constexpr Id kLoadButton = 103;
constexpr Id kQuitButton = 104;
constexpr Id kGuideButton = 105;
constexpr Id kGuideClose = 106;
constexpr Id kTab = 110;  // + Page
static_assert(kItem + DisplayMenu::kItems <= kClose);
static_assert(kGuideClose < kTab);  // the buttons before the tabs

constexpr std::int32_t kSide = 24;  ///< the window's margin
constexpr std::int32_t kTabY = 58;
constexpr std::int32_t kTabH = 36;
constexpr std::int32_t kTabGap = 8;
constexpr std::int32_t kGroupY = 106;
constexpr std::int32_t kMostRows = 9;  ///< the group as high as the fullest tab's, so the window keeps its size
constexpr std::int32_t kGroupH = 12 + kMostRows * DisplayMenu::kRowH + 12;
constexpr std::int32_t kLabelX = 40;
constexpr std::int32_t kPercentW = 96;  ///< the value beside a slider
constexpr std::int32_t kValueW = DisplayMenu::kWidth - 40 - DisplayMenu::kValueX;
constexpr std::int32_t kLabelW = DisplayMenu::kValueX - 8 - kLabelX;

using Page = DisplayMenu::Page;
constexpr std::array<std::string_view, DisplayMenu::kPages> kPageLabels = {
    "display.page.screen", "display.page.sound", "display.page.controls", "display.page.world", "display.page.game"};
constexpr std::array<std::string_view, DisplayMenu::kPages> kPageHints = {
    "display.hint.screen", "display.hint.sound", "display.hint.controls", "display.hint.world", "display.hint.game"};
constexpr std::array<Page, DisplayMenu::kItems> kPageOf = {
    Page::Screen,    // Mode
    Page::Screen,    // WindowSize
    Page::Screen,    // UiScale
    Page::Controls,  // Zoom
    Page::Controls,  // ZoomDrawing
    Page::Screen,    // Vsync
    Page::Controls,  // UnitOrders
    Page::Controls,  // EdgeScroll
    Page::Controls,  // EdgeSpeed
    Page::Controls,  // GrabMouse
    Page::Game,      // GoodsTrend
    Page::Game,      // RivalWars
    Page::Game,      // EventSpeed
    Page::Game,      // OffscreenOrders
    Page::Game,      // PlantFields
    Page::Game,      // UnpaidBlueprints
    Page::Controls,  // ClickRoads
    Page::Controls,  // QuickBuild
    Page::Screen,    // Graphics
    Page::World,     // DayNight
    Page::World,     // Seasons
    Page::World,     // ShowDate
    Page::World,     // Precipitation
    Page::Game,      // Autosave
    Page::Sound,     // Music
    Page::Sound,     // MusicVolume
    Page::Sound,     // Effects
    Page::Sound,     // EffectVolume
    Page::Game,      // GameFolder
    Page::Game,      // Language
    Page::Controls,  // PadMouse
    Page::Screen,    // BatterySaver
};

constexpr bool fits_the_group() {
    for (std::size_t p = 0; p < DisplayMenu::kPages; ++p) {
        std::int32_t rows = 0;
        for (const Page q : kPageOf) {
            rows += static_cast<std::size_t>(q) == p ? 1 : 0;
        }
        if (rows > kMostRows) {
            return false;
        }
    }
    return true;
}
static_assert(fits_the_group(), "a tab has more rows than its group holds");

constexpr std::array<std::string_view, DisplayMenu::kItems> kLabels = {
    "display.mode",          "display.size",
    "display.ui_scale",      "display.zoom",
    "display.zoom_drawing",  "display.vsync",
    "display.unit_orders",   "display.edge_scroll",
    "display.edge_speed",    "display.grab_mouse",
    "display.goods_trend",   "display.rival_wars",
    "display.event_speed",   "display.offscreen_orders",
    "display.plant_fields",  "display.unpaid_blueprints",
    "display.click_roads",   "display.quick_build",
    "display.graphics",      "display.day_night",
    "display.seasons",       "display.show_date",
    "display.precipitation", "display.autosave",
    "display.music",         "display.music_volume",
    "display.effects",       "display.effect_volume",
    "display.game_folder",   "display.language",
    "display.pad_mouse",     "display.battery_saver"};

/// UTF-8 as the texts of the current language are drawn.
std::string shown(std::string_view utf8) {
    return ui::from_utf8(utf8, ui::text_encoding(ui::current_language()));
}

/// The end of the installation's path, which fits the button; the whole path is below the rows.
std::string folder_name(std::string_view utf8) {
    std::filesystem::path path = annokit::core::path_from_utf8(utf8);
    if (!path.has_filename()) {
        path = path.parent_path();
    }
    return shown(annokit::core::path_to_utf8(path.filename()));
}

/// The hint below the rows of a tab.
std::string hint(const DisplayModel& model, DisplayMenu::Page page) {
    std::string text =
        ui::tr(page == DisplayMenu::Page::Screen && ui::steppers() ? "display.hint.screen.touch"
                                                                   : kPageHints[static_cast<std::size_t>(page)]);
    if (page == DisplayMenu::Page::Game && model.handheld) {
        text += '\n';
        text += ui::tr("display.hint.savegames");
    } else if (page == DisplayMenu::Page::Game && (model.folder_fixed || !model.installation_changeable)) {
        text += '\n';
        text += ui::tr(model.folder_fixed ? "display.hint.folder_fixed" : "display.hint.folder_in_menu");
    }
    return text;
}

/// The hint with the installation's path in one line of `width` design units: a longer path loses
/// folders at its start, since its end tells the installations apart.
std::string folder_hint(const ui::Font* font, std::string_view folder, std::int32_t width) {
    const std::string path = shown(folder);
    std::string text = ui::tr("display.hint.folder", {path});
    for (std::size_t cut = 0; ui::text_width(font, text) > width;) {
        cut = path.find_first_of("/\\", cut + 1);
        if (cut == std::string::npos) {
            break;  // the last folder alone is too long: the form cuts its end
        }
        text = ui::tr("display.hint.folder", {"..." + path.substr(cut)});
    }
    return text;
}

std::string on_off(bool on) {
    return ui::tr(on ? "display.on" : "display.off");
}

constexpr std::int32_t kVolumeStep = 5;  ///< percent

/// A volume of the settings (1/100 dB) in percent of its slider, as the side panel's sliders run.
std::int32_t volume_percent(std::int32_t centibel) {
    return std::clamp(100 - centibel * 100 / audio::kMinVolume, 0, 100);
}

std::int32_t volume_at(double position) {
    const auto percent = static_cast<std::int32_t>(std::lround(std::clamp(position, 0.0, 1.0) * 100.0));
    return audio::kMinVolume - audio::kMinVolume / 100 * percent;
}

/// The volume a row's slider sets; nullptr for the other rows.
std::int32_t* volume_of(DisplayModel& model, DisplayMenu::Item item) {
    return item == DisplayMenu::Item::MusicVolume    ? &model.audio.music_volume
           : item == DisplayMenu::Item::EffectVolume ? &model.audio.effect_volume
                                                     : nullptr;
}

bool is_slider(DisplayMenu::Item item) {
    using Item = DisplayMenu::Item;
    return item == Item::EdgeSpeed || item == Item::Autosave || item == Item::MusicVolume || item == Item::EffectVolume;
}

/// Where a slider's knob rests.
double slider_position(const DisplayModel& model, DisplayMenu::Item item) {
    switch (item) {
        case DisplayMenu::Item::EdgeSpeed:
            return edge_speed_position(model.settings.edge_speed);
        case DisplayMenu::Item::Autosave:
            return autosave_position(model.settings.autosave_minutes);
        case DisplayMenu::Item::MusicVolume:
            return volume_percent(model.audio.music_volume) / 100.0;
        default:
            return volume_percent(model.audio.effect_volume) / 100.0;
    }
}

/// How far the controller moves it at once: to the next value, a volume by kVolumeStep.
double slider_step(DisplayMenu::Item item) {
    switch (item) {
        case DisplayMenu::Item::EdgeSpeed:
            return static_cast<double>(kEdgeSpeedStep) / (kEdgeSpeedMax - kEdgeSpeedMin);
        case DisplayMenu::Item::Autosave:
            return 1.0 / static_cast<double>(kAutosaveMinutes.size() - 1);
        default:
            return kVolumeStep / 100.0;
    }
}

}  // namespace

DisplayMenu::Page DisplayMenu::page_of(Item item) {
    return kPageOf[static_cast<std::size_t>(item)];
}

std::int32_t DisplayMenu::row_of(Item item) {
    const Page page = page_of(item);
    std::int32_t row = 0;
    for (std::size_t i = 0; i < static_cast<std::size_t>(item); ++i) {
        row += kPageOf[i] == page ? 1 : 0;
    }
    return row;
}

std::string DisplayMenu::language_name(std::string_view code) {
    const ui::Catalogue texts = ui::builtin_catalogue(code, ui::text_encoding(ui::current_language()));
    const std::string* name = texts.find("language.name");
    return name != nullptr ? *name : std::string(code);
}

std::string DisplayMenu::value_text(const DisplayModel& model, Item item) {
    const DisplaySettings& s = model.settings;
    switch (item) {
        case Item::Mode:
            return ui::tr(s.fullscreen ? "display.fullscreen" : "display.window");
        case Item::WindowSize:
            if (s.fullscreen) {
                return ui::tr("display.size_desktop");
            }
            return ui::tr("display.size_value",
                          {std::to_string(model.window.width), std::to_string(model.window.height)});
        case Item::UiScale:
            if (s.ui_scale == kFingerScale) {
                return ui::tr("display.ui_fingers");
            }
            if (s.ui_scale <= 0) {
                return ui::tr("display.ui_auto");
            }
            return ui::tr("display.percent", {std::to_string(s.ui_scale)});
        case Item::Zoom:
            return ui::tr(s.free_zoom ? "display.zoom_free" : "display.zoom_steps");
        case Item::ZoomDrawing:
            return ui::tr(s.smooth_zoom ? "display.zoom_smooth" : "display.zoom_pixels");
        case Item::Vsync:
            return on_off(s.vsync);
        case Item::BatterySaver:
            return s.battery_saver == BatterySaver::Low ? ui::tr("display.battery_low")
                                                        : on_off(s.battery_saver == BatterySaver::On);
        case Item::UnitOrders:
            return ui::tr(s.original_mouse ? "display.unit_orders.left" : "display.unit_orders.right");
        case Item::PadMouse:
            return ui::tr(s.pad_mouse ? "display.pad_mouse.on" : "display.pad_mouse.off");
        case Item::EdgeScroll:
            return on_off(s.edge_scroll);
        case Item::EdgeSpeed:
            return ui::tr("display.percent", {std::to_string(s.edge_speed)});
        case Item::GrabMouse:
            return on_off(s.grab_mouse);
        case Item::GoodsTrend:
            return on_off(s.goods_trend);
        case Item::RivalWars:
            return on_off(s.rival_wars);
        case Item::EventSpeed: {
            static constexpr std::array<std::string_view, 3> kKeys = {
                "display.event_speed.normal", "display.event_speed.attacks", "display.event_speed.keep"};
            return ui::tr(kKeys[std::min<std::size_t>(static_cast<std::size_t>(s.event_speed), kKeys.size() - 1)]);
        }
        case Item::OffscreenOrders:
            return on_off(s.offscreen_orders);
        case Item::PlantFields:
            return on_off(s.plant_fields);
        case Item::UnpaidBlueprints:
            return on_off(s.unpaid_blueprints);
        case Item::ClickRoads:
            return on_off(click_roads_on(s, model.controller));
        case Item::QuickBuild:
            return on_off(s.quick_build);
        case Item::Graphics:
            return ui::tr(s.classic_graphics ? "display.graphics_classic" : "display.graphics_modern");
        case Item::DayNight:
            return on_off(s.day_night);
        case Item::Seasons:
            return on_off(s.seasons);
        case Item::ShowDate:
            return on_off(s.show_date);
        case Item::Precipitation:
            return on_off(s.precipitation);
        case Item::Autosave:
            if (s.autosave_minutes <= 0) {
                return on_off(false);
            }
            return ui::tr("display.minutes", {std::to_string(s.autosave_minutes)});
        case Item::Music:
            return on_off(model.audio.music);
        case Item::MusicVolume:
            return ui::tr("display.percent", {std::to_string(volume_percent(model.audio.music_volume))});
        case Item::Effects:
            return on_off(model.audio.effects);
        case Item::EffectVolume:
            return ui::tr("display.percent", {std::to_string(volume_percent(model.audio.effect_volume))});
        case Item::GameFolder:
            if (model.handheld) {
                return ui::tr("display.savegames.value");
            }
            return folder_name(model.game_folder);
        case Item::Language:
            return language_name(model.language);
    }
    return {};
}

bool DisplayMenu::choose(DisplayModel& model, Item item, bool forward) {
    DisplaySettings& s = model.settings;
    switch (item) {
        case Item::Mode:
            s.fullscreen = !s.fullscreen;
            return true;
        case Item::WindowSize: {
            if (s.fullscreen) {
                return false;
            }
            const WindowSize next =
                forward ? next_window_size(model.sizes, model.window) : previous_window_size(model.sizes, model.window);
            s.window_width = next.width;
            s.window_height = next.height;
            model.window = next;
            return true;
        }
        case Item::UiScale:
            s.ui_scale = forward ? next_ui_scale(s.ui_scale) : previous_ui_scale(s.ui_scale);
            return true;
        case Item::Zoom:
            s.free_zoom = !s.free_zoom;
            return true;
        case Item::ZoomDrawing:
            if (!s.free_zoom) {
                return false;  // the original's levels are always drawn at whole scales
            }
            s.smooth_zoom = !s.smooth_zoom;
            return true;
        case Item::BatterySaver:
            s.battery_saver =
                static_cast<BatterySaver>((static_cast<unsigned>(s.battery_saver) + (forward ? 1U : 2U)) % 3U);
            return true;
        case Item::Vsync:
            s.vsync = !s.vsync;
            return true;
        case Item::UnitOrders:
            s.original_mouse = !s.original_mouse;
            return true;
        case Item::PadMouse:
            s.pad_mouse = !s.pad_mouse;
            return true;
        case Item::EdgeScroll:
            s.edge_scroll = !s.edge_scroll;
            return true;
        case Item::EdgeSpeed: {
            if (!s.edge_scroll) {
                return false;
            }
            const std::int32_t next =
                std::clamp(s.edge_speed + (forward ? kEdgeSpeedStep : -kEdgeSpeedStep), kEdgeSpeedMin, kEdgeSpeedMax);
            const bool changed = next != s.edge_speed;
            s.edge_speed = next;
            return changed;
        }
        case Item::GrabMouse:
            s.grab_mouse = !s.grab_mouse;
            return true;
        case Item::GoodsTrend:
            s.goods_trend = !s.goods_trend;
            return true;
        case Item::RivalWars:
            s.rival_wars = !s.rival_wars;
            return true;
        case Item::EventSpeed: {
            constexpr std::uint8_t kValues = 3;
            const auto now = static_cast<std::uint8_t>(s.event_speed);
            s.event_speed = static_cast<EventSpeed>((now + (forward ? 1 : kValues - 1)) % kValues);
            return true;
        }
        case Item::OffscreenOrders:
            s.offscreen_orders = !s.offscreen_orders;
            return true;
        case Item::PlantFields:
            s.plant_fields = !s.plant_fields;
            return true;
        case Item::UnpaidBlueprints:
            s.unpaid_blueprints = !s.unpaid_blueprints;
            return true;
        case Item::ClickRoads:
            s.click_roads = !click_roads_on(s, model.controller);  // from now on the player's choice
            return true;
        case Item::QuickBuild:
            s.quick_build = !s.quick_build;
            return true;
        case Item::Graphics:
            s.classic_graphics = !s.classic_graphics;
            return true;
        case Item::DayNight:
            s.day_night = !s.day_night;
            return true;
        case Item::Seasons:
            s.seasons = !s.seasons;
            return true;
        case Item::ShowDate:
            if (!s.seasons) {
                return false;  // no date without the seasons
            }
            s.show_date = !s.show_date;
            return true;
        case Item::Precipitation:
            s.precipitation = !s.precipitation;
            return true;
        case Item::Autosave: {
            const std::int32_t next = next_autosave(s.autosave_minutes, forward);
            const bool changed = next != s.autosave_minutes;
            s.autosave_minutes = next;
            return changed;
        }
        case Item::Music:
            model.audio.music = !model.audio.music;
            return true;
        case Item::Effects:
            model.audio.effects = !model.audio.effects;
            return true;
        case Item::MusicVolume:
        case Item::EffectVolume: {
            std::int32_t& volume = item == Item::MusicVolume ? model.audio.music_volume : model.audio.effect_volume;
            const std::int32_t percent = volume_percent(volume) + (forward ? kVolumeStep : -kVolumeStep);
            const std::int32_t next = volume_at(percent / 100.0);
            const bool changed = next != volume;
            volume = next;
            return changed;
        }
        case Item::GameFolder:
        case Item::Language:
            return false;  // asked for by the viewer (Result::GameFolder, Result::Language)
    }
    return false;
}

std::vector<ui::DrawItem> DisplayMenu::draw(const DisplayModel& model,
                                            const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    layout(model, m_form.font(fonts));
    return m_form.draw(fonts);
}

bool DisplayMenu::holding_quit() const noexcept {
    return m_form.pressed() == kQuitButton && m_form.hovered() == kQuitButton;
}

DisplayMenu::Result DisplayMenu::mouse(std::int32_t x, std::int32_t y, bool down, DisplayModel& model,
                                       ui::MouseButton button) {
    layout(model);
    const auto id = m_form.mouse(x, y, down, button);
    if (!id) {
        // A volume is heard while its slider is dragged.
        for (const Item item : {Item::MusicVolume, Item::EffectVolume}) {
            const auto at = m_form.sliding(kItem + static_cast<Id>(item));
            std::int32_t* volume = volume_of(model, item);
            if (at && volume != nullptr && *volume != volume_at(*at)) {
                *volume = volume_at(*at);
                return Result::AudioHeld;
            }
        }
        return Result::None;
    }
    if (*id == kClose) {
        return Result::Close;
    }
    if (*id == kGuideButton) {
        show_guide(false);
        return Result::None;
    }
    if (*id == kGuideClose) {
        return close_guide() ? Result::None : Result::Close;
    }
    if (*id == kKeysButton) {
        return Result::Keys;
    }
    if (*id == kSaveButton) {
        return Result::Save;
    }
    if (*id == kLoadButton) {
        return Result::Load;
    }
    if (*id == kQuitButton) {
        return Result::Quit;
    }
    if (*id >= kTab && *id < kTab + static_cast<Id>(kPages)) {
        m_page = static_cast<Page>(*id - kTab);
        return Result::None;
    }
    if (*id == kItem + static_cast<Id>(Item::EdgeSpeed)) {
        // The slider, let go: the nearest step.
        const std::int32_t speed = edge_speed_at(m_form.slid_to());
        const bool changed = speed != model.settings.edge_speed;
        model.settings.edge_speed = speed;
        return changed ? Result::Changed : Result::None;
    }
    if (*id == kItem + static_cast<Id>(Item::Autosave)) {
        const std::int32_t minutes = autosave_at(m_form.slid_to());
        const bool changed = minutes != model.settings.autosave_minutes;
        model.settings.autosave_minutes = minutes;
        return changed ? Result::Changed : Result::None;
    }
    if (*id >= kItem && *id < kItem + static_cast<Id>(kItems)) {
        const bool forward = m_form.clicked_with() == ui::MouseButton::Left;
        const auto item = static_cast<Item>(*id - kItem);
        if (std::int32_t* volume = volume_of(model, item)) {
            *volume = volume_at(m_form.slid_to());
            return item == Item::EffectVolume ? Result::EffectVolume : Result::Audio;
        }
        if (item == Item::GameFolder) {
            return model.handheld ? Result::Savegames : Result::GameFolder;
        }
        if (item == Item::Language) {
            return Result::Language;
        }
        if (!choose(model, item, forward)) {
            return Result::None;
        }
        return page_of(item) == Page::Sound ? Result::Audio : Result::Changed;
    }
    return Result::None;
}

void DisplayMenu::layout_guide(std::int32_t height) {
    ui::Form& f = m_form;
    f.panel(Rect{0, 0, kWidth, height});
    f.label(Rect{kSide, 14, kWidth - 2 * kSide, 40}, ui::tr("touch.guide.title"), Align::Left, Tone::Heading);
    constexpr std::array<std::string_view, 7> kRows = {"tap", "double", "drag", "two", "hold", "select", "build"};
    constexpr std::int32_t kTop = 62;
    constexpr std::int32_t kNameW = 190;
    const std::int32_t row = (height - 62 - kTop) / static_cast<std::int32_t>(kRows.size());
    for (std::size_t i = 0; i < kRows.size(); ++i) {
        const std::int32_t y = kTop + static_cast<std::int32_t>(i) * row;
        const std::string key = "touch.guide." + std::string(kRows[i]);
        f.label(Rect{kSide, y, kNameW, 24}, ui::tr(key), Align::Left, Tone::Heading);
        f.paragraph(Rect{kSide + kNameW, y, kWidth - 2 * kSide - kNameW, 48}, ui::tr(key + ".text"));
    }
    f.button(kGuideClose, Rect{kWidth - kSide - 180, height - 54, 180, 40}, ui::tr("touch.guide.close"));
}

void DisplayMenu::layout(const DisplayModel& model, const ui::Font* font) {
    ui::Form& f = m_form;
    f.clear();
    const std::int32_t height = DisplayMenu::height(model);
    if (guide_shown()) {
        layout_guide(height);
        return;
    }
    f.panel(Rect{0, 0, kWidth, height});
    f.label(Rect{kSide, 14, kWidth - 2 * kSide, 40}, ui::tr("display.title"), Align::Left, Tone::Heading);
    // The tabs, the one shown selected; below them its rows in a group's frame.
    constexpr auto kPagesN = static_cast<std::int32_t>(kPages);
    const std::int32_t tab_w = (kWidth - 2 * kSide - (kPagesN - 1) * kTabGap) / kPagesN;
    for (std::int32_t p = 0; p < kPagesN; ++p) {
        f.tab(kTab + p, Rect{kSide + p * (tab_w + kTabGap), kTabY, tab_w, kTabH},
              ui::tr(kPageLabels[static_cast<std::size_t>(p)]), static_cast<Page>(p) == m_page);
    }
    f.panel(Rect{kSide, kGroupY, kWidth - 2 * kSide, kGroupH});
    for (std::size_t i = 0; i < kItems; ++i) {
        const auto item = static_cast<Item>(i);
        if (page_of(item) != m_page || (item == Item::BatterySaver && !model.handheld)) {
            continue;
        }
        const std::int32_t y = kRowY + row_of(item) * kRowH;
        const bool used =
            !(item == Item::WindowSize && model.settings.fullscreen) &&
            !(item == Item::ZoomDrawing && !model.settings.free_zoom) &&
            !(item == Item::EdgeSpeed && !model.settings.edge_scroll) &&
            !(item == Item::ShowDate && !model.settings.seasons) && !(item == Item::PadMouse && !model.controller) &&
            !(item == Item::MusicVolume && !model.audio.music) &&
            !(item == Item::EffectVolume && !model.audio.effects) &&
            !(item == Item::GameFolder && !model.handheld && (model.folder_fixed || !model.installation_changeable)) &&
            !(item == Item::Language && (model.languages.size() < 2 || !model.installation_changeable));
        f.label(Rect{kLabelX, y, kLabelW, kRowH - 4},
                ui::tr(item == Item::GameFolder && model.handheld ? "display.savegames" : kLabels[i]), Align::Left,
                used ? Tone::Normal : Tone::Dim);
        const Id id = kItem + static_cast<Id>(i);
        const Rect value{kValueX, y, kValueW, kRowH - 6};
        if (is_slider(item)) {
            // A slider, with its value beside it; while it is dragged the value it would take.
            // (A volume's is in the model already.)
            DisplayModel shown = model;
            if (const auto at = f.sliding(id)) {
                if (item == Item::EdgeSpeed) {
                    shown.settings.edge_speed = edge_speed_at(*at);
                } else if (item == Item::Autosave) {
                    shown.settings.autosave_minutes = autosave_at(*at);
                }
            }
            const double position = slider_position(model, item);
            f.slider(id, Rect{value.x, value.y, value.w - kPercentW, value.h}, position, used, slider_step(item));
            f.label(Rect{value.x + value.w - kPercentW, value.y, kPercentW, value.h}, value_text(shown, item),
                    Align::Right, used ? Tone::Normal : Tone::Dim);
            continue;
        }
        if (item == Item::GameFolder || item == Item::Language) {
            f.button(id, value, value_text(model, item), used);
            continue;
        }
        f.cycle_button(id, value, value_text(model, item), used);
    }
    const std::int32_t below = kGroupY + kGroupH + 8;
    const std::string below_rows = model.in_game && model.quick_quit && f.hovered() == kQuitButton
                                       ? ui::tr("display.quit_game.hint")
                                       : hint(model, m_page);
    if (m_page == Page::Game && !model.handheld) {
        // The installation's path in the last of the hint's three lines, which the hint leaves free.
        constexpr std::int32_t kLine = 22;
        constexpr std::int32_t kLineW = kWidth - 2 * kSide;
        f.paragraph(Rect{kSide, below, kLineW, 2 * kLine}, below_rows, Tone::Dim, kLine);
        f.label(Rect{kSide, below + 2 * kLine, kLineW, kLine},
                folder_hint(font, model.game_folder, kLineW - 2 * ui::kTextPadding), Align::Left, Tone::Dim);
    } else {
        f.paragraph(Rect{kSide, below, kWidth - 2 * kSide, kHeight - below - 60}, below_rows, Tone::Dim);
    }
    if (model.in_game) {
        // The game's own row above the bottom one, as a modern game's menu on Escape.
        constexpr std::int32_t kGap = 12;
        constexpr std::int32_t kButtonW = (kWidth - 2 * kSide - 2 * kGap) / 3;
        const std::int32_t y = height - 54 - kGameRowH;
        f.button(kSaveButton, Rect{kSide, y, kButtonW, 40}, ui::tr("display.save_game"));
        f.button(kLoadButton, Rect{kSide + kButtonW + kGap, y, kButtonW, 40}, ui::tr("display.load_game"),
                 !model.multiplayer);
        f.button(kQuitButton, Rect{kSide + 2 * (kButtonW + kGap), y, kButtonW, 40}, ui::tr("display.quit_game"));
    }
    if (ui::steppers()) {
        f.button(kKeysButton, Rect{kSide, height - 54, 210, 40}, ui::tr("display.keys"));
        f.button(kGuideButton, Rect{kSide + 222, height - 54, 200, 40}, ui::tr("display.touch_guide"));
    } else {
        f.button(kKeysButton, Rect{kSide, height - 54, 260, 40}, ui::tr("display.keys"));
    }
    f.button(kClose, Rect{kWidth - kSide - 180, height - 54, 180, 40},
             ui::tr(model.in_game ? "display.back_to_game" : "display.close"));
}

}  // namespace o1602::app
