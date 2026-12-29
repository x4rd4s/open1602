// SPDX-License-Identifier: GPL-3.0-or-later
#include "side_panels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

#include "banner_graphic.hpp"

#include "annokit/core/text.hpp"

#include "o1602/sim/game_data.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

namespace o1602::app {

namespace {

// BAU.GAD.
constexpr std::int32_t kRotateLeft = 31021;
constexpr std::int32_t kRotateRight = 31022;
constexpr std::int32_t kAutoAlign = 31023;
constexpr std::int32_t kPreviewShadow = 31031;
constexpr std::int32_t kPreview = 31032;
constexpr std::int32_t kTitle = 31033;
constexpr std::int32_t kFirstCost = 31041;  // tools, wood, bricks, cannons, gold, running cost
constexpr std::int32_t kFirstCostIcon = 31051;
constexpr std::int32_t kCosts = 6;
constexpr std::int32_t kChainFirst = 31061;  // 2nd input (icon, frame, arrow), input (..), product (icon, frame)
constexpr std::int32_t kChainLast = 31068;
constexpr std::int32_t kPreviewBlock = 3;  // BAUHAUS
constexpr std::int32_t kPreviewW = 160;    // the preview's box (gadget size)
constexpr std::int32_t kPreviewH = 110;

/// BAU.GAD with the templates' button (Open1602) in the free place below the right turning arrow:
/// above the categories stand the costs of the building shown.
assets::GadgetLayout with_templates_button(assets::GadgetLayout bau) {
    assets::Gadget g;
    g.id = BuildPanel::kTemplatesButton;
    g.kind = assets::GadgetKind::Graphic;
    g.base = static_cast<std::int32_t>(bau.gadgets.size());
    g.pos = {209, 467};
    g.size = {40, 38};
    bau.gadgets.push_back(g);
    return bau;
}

/// LEISTE lines of the build menu's gadgets.
std::optional<std::size_t> bau_help(std::int32_t id, bool auto_align) {
    if (id >= 31001 && id <= 31008) {
        return static_cast<std::size_t>(23 + id - 31001);
    }
    switch (id) {
        case kRotateLeft:
            return 13;
        case kRotateRight:
            return 14;
        case kAutoAlign:
            return auto_align ? 16 : 15;
        case kPreview:
            return 12;
        case kFirstCost + 0:
            return 17;
        case kFirstCost + 1:
            return 18;
        case kFirstCost + 2:
            return 19;
        case kFirstCost + 3:
            return 21;
        case kFirstCost + 4:
            return 20;
        case kFirstCost + 5:
            return 22;
        default:
            return std::nullopt;
    }
}

/// Moves a pop-up made by ui::build_popup() so that its icons stand around `at` (side panel
/// pixels), inside `bounds`; its backdrop then covers all of `bounds`, so that a press anywhere
/// beside the icons closes it.
void float_popup(assets::GadgetLayout& layout, const BuildPanel::Floating& at, double scale) {
    if (!(scale > 0.0)) {
        return;
    }
    const auto design = [scale](std::int32_t px) { return static_cast<std::int32_t>(std::lround(px / scale)); };
    std::int32_t left = std::numeric_limits<std::int32_t>::max();
    std::int32_t top = left;
    std::int32_t right = std::numeric_limits<std::int32_t>::min();
    std::int32_t bottom = right;
    for (const assets::Gadget& g : layout.gadgets) {
        if (g.id != ui::kPopupBackdrop) {
            left = std::min(left, g.pos[0]);
            top = std::min(top, g.pos[1]);
            right = std::max(right, g.pos[0] + g.size[0]);
            bottom = std::max(bottom, g.pos[1] + g.size[1]);
        }
    }
    if (left > right) {
        return;
    }
    const ui::Rect b{design(at.bounds.x), design(at.bounds.y), design(at.bounds.w), design(at.bounds.h)};
    const std::int32_t w = right - left;
    const std::int32_t h = bottom - top;
    const std::int32_t x = std::clamp(design(at.x) - w / 2, b.x, std::max(b.x, b.x + b.w - w));
    const std::int32_t y = std::clamp(design(at.y) - h / 2, b.y, std::max(b.y, b.y + b.h - h));
    for (assets::Gadget& g : layout.gadgets) {
        if (g.id == ui::kPopupBackdrop) {
            g.pos = {b.x, b.y};
            g.size = {b.w, b.h};
        } else {
            g.pos[0] += x - left;
            g.pos[1] += y - top;
        }
    }
}

}  // namespace

// ---- Build menu ----------------------------------------------------------------------------------

BuildPanel::BuildPanel(assets::GadgetLayout bau, const ui::BuildMenuDefinition& menu, const assets::TextTable* texts)
    : m_bau(with_templates_button(std::move(bau)), 1.0),
      m_layout(m_bau.layout()),
      m_menu(&menu),
      m_texts(texts),
      m_category(menu.default_category) {
    m_gfx_bauhaus = m_layout.constant("GFXBAUHAUS").value_or(m_gfx_bauhaus);
    m_gfx_ware = m_layout.constant("GFXWARE").value_or(m_gfx_ware);
    m_bau.set_selected(m_category, true);
    m_bau.set_visible(kTemplatesButton, false);
    m_templates.button = kTemplatesButton;
}

void BuildPanel::set_templates(const std::vector<TemplateIcon>& templates) {
    if (m_popup && m_popup_category == kTemplatesButton) {
        m_popup.reset();  // its icons are no longer these
    }
    m_templates.rows.clear();
    for (std::size_t i = 0; i < std::min(templates.size(), ui::kMaxPopupRows * ui::kMaxRowIcons); ++i) {
        if (i % ui::kMaxRowIcons == 0) {
            m_templates.rows.emplace_back();
        }
        ui::BuildButton b;
        if (const ui::BuildButton* icon = m_menu->button_of(templates[i].building)) {
            b = *icon;
        } else {
            b.picture = "open1602:templates";
        }
        b.text = -1;
        b.name = templates[i].name;
        m_templates.rows.back().push_back(std::move(b));
    }
    m_bau.set_visible(kTemplatesButton, !templates.empty());
}

void BuildPanel::set_scale(double scale) {
    m_bau.set_scale(scale);
    if (m_popup) {
        m_popup->set_scale(scale);
    }
}

std::string BuildPanel::name_of(const ui::BuildCategory& category, std::size_t index) const {
    static const std::vector<std::string> kNone;
    return category.name(index, m_texts != nullptr ? m_texts->section(category.names) : kNone);
}

bool BuildPanel::demolish() const noexcept {
    const ui::BuildCategory* c = m_menu->category(m_category);
    return c != nullptr && c->demolish && m_tool == Tool::Demolish;
}

bool BuildPanel::copy() const noexcept {
    const ui::BuildCategory* c = m_menu->category(m_category);
    return c != nullptr && c->demolish && m_tool == Tool::Copy;
}

bool BuildPanel::moving() const noexcept {
    const ui::BuildCategory* c = m_menu->category(m_category);
    return c != nullptr && c->demolish && m_tool == Tool::Move;
}

bool BuildPanel::pipette() const noexcept {
    const ui::BuildCategory* c = m_menu->category(m_category);
    return c != nullptr && c->demolish && m_tool == Tool::Pipette;
}

void BuildPanel::show_tool(Tool tool) {
    for (const ui::BuildCategory& c : m_menu->categories) {
        if (c.demolish) {
            m_popup.reset();
            m_bau.set_selected(m_category, false);
            m_category = c.button;
            m_bau.set_selected(m_category, true);
            m_tool = tool;
            return;
        }
    }
}

ui::BuildCategory BuildPanel::tools_category(std::int32_t button) const {
    ui::BuildCategory tools;
    tools.button = button;
    tools.demolish = true;
    tools.names = "ABRISS";  // "Abreißen" in the game's own language
    const auto tool = [](Tool t, const char* icon, const char* name) {
        ui::BuildButton b;
        b.id = static_cast<std::uint32_t>(t);
        b.picture = icon;
        b.name = ui::tr(name);  // already Windows-1252
        return b;
    };
    ui::BuildButton demolish = tool(Tool::Demolish, "open1602:demolish", "build.tool.demolish");
    if (m_texts != nullptr && !m_texts->section("ABRISS").empty()) {
        demolish.text = 0;
    }
    tools.rows.push_back({demolish, tool(Tool::Copy, "open1602:copy", "build.tool.copy"),
                          tool(Tool::Blueprint, "open1602:blueprint", "build.tool.blueprint"),
                          tool(Tool::Move, "open1602:move", "build.tool.move")});
    // A row holds four icons: the templates and the pipette above the tools.
    tools.rows.push_back({tool(Tool::Templates, "open1602:templates", "build.tool.templates"),
                          tool(Tool::Pipette, "open1602:pipette", "build.tool.pipette")});
    return tools;
}

std::optional<std::uint32_t> BuildPanel::current(const Available& available) {
    const ui::BuildCategory* c = m_menu->category(m_category);
    if (c == nullptr || c->demolish) {
        return std::nullopt;
    }
    std::size_t& picked = m_picked[m_category];
    if (const auto id = c->at(picked); id && available(*id)) {
        return id;
    }
    // The remembered building is not (or no longer) available: the first one that is.
    for (std::size_t i = 0; i < c->size(); ++i) {
        if (const auto id = c->at(i); id && available(*id)) {
            picked = i;
            return id;
        }
    }
    return std::nullopt;
}

BuildPanel::Action BuildPanel::shown_action(const Available& available) {
    if (demolish()) {
        return Action{Action::Kind::Demolish, 0, 0};
    }
    if (copy()) {
        return Action{Action::Kind::Copy, 0, 0};
    }
    if (moving()) {
        return Action{Action::Kind::Move, 0, 0};
    }
    if (pipette()) {
        return Action{Action::Kind::Pipette, 0, 0};
    }
    if (const auto id = current(available)) {
        return Action{Action::Kind::Pick, *id, 0};
    }
    return Action{Action::Kind::Off, 0, 0};
}

std::optional<BuildPanel::Action> BuildPanel::right_click(std::int32_t x, std::int32_t y, const Available& available) {
    if (!m_popup) {
        return std::nullopt;
    }
    m_popup->drop_press();
    (void)m_popup->mouse(x, y, false);  // only finds the icon under the mouse
    const std::optional<std::int32_t> over = m_popup->hovered();
    if (!over || *over < ui::kPopupSlot || *over >= ui::kPopupSlot + 1000) {
        m_popup.reset();
        return std::nullopt;
    }
    bool consumed = false;
    (void)mouse(x, y, true, available, consumed);
    const std::optional<Action> action = mouse(x, y, false, available, consumed);
    m_popup.reset();  // an unavailable icon closes it as well
    return action;
}

bool BuildPanel::show(std::uint32_t id) {
    const ui::BuildCategory* c = m_menu->category_of(id);
    if (c == nullptr) {
        return false;
    }
    m_popup.reset();  // an open pop-up (the tools') belongs to the category left
    m_bau.set_selected(m_category, false);
    m_category = c->button;
    m_building_category = m_category;
    m_bau.set_selected(m_category, true);
    m_picked[m_category] = c->index_of(id).value_or(0);
    return true;
}

void BuildPanel::open_popup(const ui::BuildCategory& category, const Available& available, std::int32_t x,
                            std::int32_t y, std::optional<Floating> floating) {
    std::vector<bool> ok(category.size());
    for (std::size_t i = 0; i < ok.size(); ++i) {
        const auto id = category.at(i);
        ok[i] = id && available(*id);
    }
    const assets::Gadget* button = m_layout.find(category.button);
    if (button == nullptr) {
        return;
    }
    // Open1602: the pop-up stands above all category buttons, not just above the one pressed, so
    // that it never covers another category (the original puts it right above its button, over
    // the upper row).
    assets::Gadget anchor = *button;
    if (category.button == kTemplatesButton) {
        anchor.pos[1] = ui::kDesignHeight;  // stands above the categories, not over them
    }
    for (const ui::BuildCategory& c : m_menu->categories) {
        if (const assets::Gadget* other = m_layout.find(c.button)) {
            anchor.pos[1] = std::min(anchor.pos[1], other->pos[1]);
        }
    }
    assets::GadgetLayout layout = ui::build_popup(category, ok, anchor, m_gfx_bauhaus, m_menu->locked_icon_offset);
    m_floating = floating.has_value();
    if (floating) {
        float_popup(layout, *floating, m_bau.scale());
    }
    m_popup.emplace(std::move(layout), m_bau.scale());
    ui::show_popup_patches(*m_popup);
    m_popup_category = category.button;
    if (floating || category.button == kTemplatesButton) {
        return;  // opened from the quick build menu or by a click let go: no button is held
    }
    // The button is still held: the pop-up takes over this press, so that dragging onto an icon
    // and letting go there picks it. The panel underneath lets go of it: the release goes to the
    // pop-up, and a press on another category while the pop-up is open must open that one at once.
    (void)m_popup->mouse(x, y, true);
    m_bau.drop_press();
}

std::optional<BuildPanel::Action> BuildPanel::open_category(std::int32_t button, std::int32_t x, std::int32_t y,
                                                            const Available& available,
                                                            std::optional<Floating> floating) {
    const ui::BuildCategory* c = m_menu->category(button);
    if (c == nullptr) {
        return std::nullopt;
    }
    std::optional<Action> action;
    const bool other = button != m_category;
    const bool copy_in_hand = copy();
    m_bau.set_selected(m_category, false);
    m_category = button;
    m_bau.set_selected(m_category, true);
    if (c->demolish) {
        // Open1602: the tools in a pop-up like the buildings' (demolish, copy). The button stays the
        // demolish button: demolish is in hand at once, whatever tool was picked last. The
        // blueprint switch still goes back to a copy tool in hand.
        m_copy_before_tools = copy_in_hand;
        m_tool = Tool::Demolish;
        action = Action{Action::Kind::Demolish, 0, 0};
        m_tools = tools_category(c->button);
        open_popup(
            m_tools, [this](std::uint32_t id) { return static_cast<Tool>(id) != Tool::Move || m_moving; }, x, y,
            floating);
    } else {
        m_building_category = button;
        open_popup(*c, available, x, y, floating);
        if (other) {
            // What the panel shows is what the map builds: the category's remembered building is
            // in hand at once, also when the pop-up closes without a pick or the map is clicked
            // while it is open.
            action = shown_action(available);
        }
    }
    return action;
}

std::optional<BuildPanel::LastBuilding> BuildPanel::last_building(const Available& available) const {
    // Before the first press on a category: the one the build menu opens with.
    const std::int32_t category = m_building_category != 0 ? m_building_category : m_category;
    const ui::BuildCategory* c = m_menu->category(category);
    const auto at = m_picked.find(category);
    if (c == nullptr || c->demolish || at == m_picked.end()) {
        return std::nullopt;  // nothing of a category of buildings shown yet in this game
    }
    const auto id = c->at(at->second);
    const ui::BuildButton* b = c->button_at(at->second);
    if (!id || b == nullptr || !available(*id)) {
        return std::nullopt;
    }
    return LastBuilding{*id, b->sprite(m_gfx_bauhaus), name_of(*c, at->second)};
}

std::optional<ui::Rect> BuildPanel::popup_start() const {
    if (!m_popup) {
        return std::nullopt;
    }
    std::int32_t slot = ui::kPopupSlot;
    if (const auto picked = m_picked.find(m_popup_category); picked != m_picked.end()) {
        slot += static_cast<std::int32_t>(picked->second);
    }
    const auto r = m_popup->rect_of(slot);
    return r ? r : m_popup->rect_of(ui::kPopupSlot);
}

std::optional<std::string> BuildPanel::category_name(std::int32_t button, const std::vector<std::string>& leiste) {
    if (const auto line = bau_help(button, false); line && *line < leiste.size()) {
        return leiste[*line];
    }
    return std::nullopt;
}

std::optional<BuildPanel::Action> BuildPanel::mouse(std::int32_t x, std::int32_t y, bool down,
                                                    const Available& available, bool& consumed) {
    consumed = false;
    std::optional<Action> action;
    if (m_popup) {
        consumed = true;
        bool closed = false;
        for (const ui::PanelEvent& e : m_popup->mouse(x, y, down)) {
            if (e.kind == ui::PanelEvent::Kind::Pressed && e.id == ui::kPopupBackdrop) {
                // A press beside the icons closes the pop-up and goes on to the panel.
                closed = true;
            } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id >= ui::kPopupSlot &&
                       e.id < ui::kPopupSlot + 1000) {
                const ui::BuildCategory* c = m_menu->category(m_popup_category);
                const auto index = static_cast<std::size_t>(e.id - ui::kPopupSlot);
                if (m_popup_category == kTemplatesButton) {
                    if (index < m_templates.size()) {
                        m_picked[m_popup_category] = index;
                        action = Action{Action::Kind::Template, 0, 0, index};
                    }
                } else if (c != nullptr && c->demolish) {
                    // The tools' pop-up: the tool picked.
                    m_picked[m_popup_category] = index;
                    if (const auto tool = m_tools.at(index); tool && static_cast<Tool>(*tool) == Tool::Blueprint) {
                        // A switch: the menu goes back to what is in hand, the copy tool or the
                        // building shown last.
                        action = Action{Action::Kind::Blueprint, 0, 0};
                        if (m_copy_before_tools) {
                            m_tool = Tool::Copy;
                        } else {
                            // No building shown yet in this game: the menu's first category.
                            if (m_menu->category(m_building_category) == nullptr) {
                                for (const ui::BuildCategory& other : m_menu->categories) {
                                    if (!other.demolish) {
                                        m_building_category = other.button;
                                        break;
                                    }
                                }
                            }
                            m_bau.set_selected(m_category, false);
                            m_category = m_building_category;
                            m_bau.set_selected(m_category, true);
                        }
                    } else if (tool && static_cast<Tool>(*tool) == Tool::Templates) {
                        // The copy tool, waiting for a piece or a template from the list.
                        m_tool = Tool::Copy;
                        action = Action{Action::Kind::Templates, 0, 0};
                    } else if (tool && (static_cast<Tool>(*tool) != Tool::Move || m_moving)) {
                        m_tool = static_cast<Tool>(*tool);
                        const auto kind = m_tool == Tool::Copy      ? Action::Kind::Copy
                                          : m_tool == Tool::Move    ? Action::Kind::Move
                                          : m_tool == Tool::Pipette ? Action::Kind::Pipette
                                                                    : Action::Kind::Demolish;
                        action = Action{kind, 0, 0};
                    }
                } else if (c != nullptr) {
                    if (const auto id = c->at(index); id && available(*id)) {
                        m_picked[m_popup_category] = index;
                        m_building_category = m_popup_category;
                        action = Action{Action::Kind::Pick, *id, 0};
                    }
                }
                m_popup.reset();
                return action;
            }
        }
        if (!closed) {
            return action;
        }
        m_popup.reset();
        consumed = false;
    }
    for (const ui::PanelEvent& e : m_bau.mouse(x, y, down)) {
        consumed = true;
        if (e.kind == ui::PanelEvent::Kind::Pressed && e.id >= 31001 && e.id <= 31008) {
            // The categories answer the press (Menuflg): demolish at once, the others open their icons.
            if (auto a = open_category(e.id, x, y, available, std::nullopt)) {
                action = a;
            }
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && (e.id == kRotateLeft || e.id == kRotateRight)) {
            action = Action{Action::Kind::Rotate, 0, e.id == kRotateLeft ? -1 : 1};
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kTemplatesButton) {
            open_popup(m_templates, [](std::uint32_t) { return true; }, x, y);
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kAutoAlign) {
            // Flipflg: the panel has already turned it over (flag 0x6C3064).
            action = Action{Action::Kind::OrientToRoad, 0, m_bau.selected(kAutoAlign) ? 1 : 0};
        }
    }
    if (m_bau.hovered()) {
        consumed = true;
    }
    return action;
}

std::optional<std::string> BuildPanel::help(const std::vector<std::string>& leiste) const {
    if (m_popup) {
        const auto id = m_popup->hovered();
        if (id && *id >= ui::kPopupSlot && *id < ui::kPopupSlot + 1000) {
            if (m_popup_category == kTemplatesButton) {
                return name_of(m_templates, static_cast<std::size_t>(*id - ui::kPopupSlot));
            }
            if (const ui::BuildCategory* c = m_menu->category(m_popup_category); c != nullptr && c->demolish) {
                return name_of(m_tools, static_cast<std::size_t>(*id - ui::kPopupSlot));
            } else if (c != nullptr) {
                return name_of(*c, static_cast<std::size_t>(*id - ui::kPopupSlot));
            }
        }
        return std::nullopt;
    }
    if (const auto id = m_bau.hovered()) {
        if (*id == kTemplatesButton) {
            return ui::tr("build.tool.templates");
        }
        if (const auto line = bau_help(*id, m_bau.selected(kAutoAlign)); line && *line < leiste.size()) {
            return leiste[*line];
        }
    }
    return std::nullopt;
}

void BuildPanel::refresh(const assets::BuildingTable& buildings, const Available& available, std::uint8_t rotation,
                         const SpriteSize& size_of, const assets::Goods& goods) {
    const ui::BuildCategory* category = m_menu->category(m_category);
    const auto id = current(available);
    const assets::BuildingType* b = id ? buildings.by_id(*id) : nullptr;
    if (const auto icon = ui::package_icon_sprite("open1602:templates_button")) {
        const auto lit = ui::package_icon_sprite("open1602:templates_button_press").value_or(*icon);
        m_bau.set_graphic(kTemplatesButton, *icon, lit - *icon);
    }
    m_bau.set_selected(kTemplatesButton, m_popup && m_popup_category == kTemplatesButton);
    // Title: the building's name, "Abreißen", or nothing.
    if (category != nullptr && category->demolish) {
        const ui::BuildCategory tools = tools_category(category->button);
        const std::string name = name_of(tools, static_cast<std::size_t>(m_tool));
        m_bau.set_text(kTitle, m_blueprint && m_tool == Tool::Copy ? ui::tr("build.blueprint.title", {name}) : name);
        m_bau.set_visible(kTitle, true);
    } else if (b != nullptr && category != nullptr) {
        const std::string name = name_of(*category, category->index_of(*id).value_or(0));
        m_bau.set_text(kTitle, m_blueprint ? ui::tr("build.blueprint.title", {name}) : name);
        m_bau.set_visible(kTitle, true);
    } else {
        m_bau.set_visible(kTitle, false);
    }
    // Costs: goods in tons, gold, running cost while working.
    const bool show = b != nullptr;
    for (std::int32_t k = 0; k < kCosts; ++k) {
        m_bau.set_visible(kFirstCost + k, show);
        m_bau.set_visible(kFirstCostIcon + k, show);
    }
    m_bau.set_visible(kPreview, show);
    m_bau.set_visible(kPreviewShadow, show);
    for (std::int32_t g = kChainFirst; g <= kChainLast; ++g) {
        m_bau.set_visible(g, false);
    }
    if (b != nullptr) {
        const auto& c = b->build_cost;
        const std::array<std::int64_t, kCosts> values{c.tools >> 5U,   c.wood >> 5U, c.bricks >> 5U,
                                                      c.cannons >> 5U, c.money,      b->running_cost};
        for (std::int32_t k = 0; k < kCosts; ++k) {
            m_bau.set_text(kFirstCost + k, std::to_string(values[static_cast<std::size_t>(k)]));
        }
        // The preview turns with the view and the building; centred in its box.
        auto gfx = static_cast<std::int32_t>(b->build_gfx + (b->rotate != 0 ? rotation & 3U : 0U));
        if (category != nullptr) {
            // A package's own picture shows one side only.
            const ui::BuildButton* button = category->button_at(category->index_of(*id).value_or(0));
            if (button != nullptr && button->id == *id) {
                gfx = ui::package_icon_sprite(button->preview).value_or(gfx);
            }
        }
        const auto size = size_of ? size_of(kPreviewBlock, gfx) : std::nullopt;
        const std::int32_t ox = size ? (kPreviewW - size->first) / 2 : 0;
        const std::int32_t oy = size ? (kPreviewH - size->second) / 2 : 0;
        for (const std::int32_t g : {kPreview, kPreviewShadow}) {
            m_bau.set_graphic(g, gfx, 0);
            m_bau.set_offset(g, ox, oy);
        }
        // The production chain: workshops show their inputs, raw material producers their product.
        // Ware icons are GFXWARE + ware number (the first two are the empty backgrounds), or a package's.
        const auto ware_icon = [&](std::int32_t gadget, std::uint8_t ware, std::int32_t shift) {
            for (std::int32_t g = gadget; g < gadget + 3 && g <= kChainLast; ++g) {
                const assets::Gadget* original = m_layout.find(g);
                if (original == nullptr) {
                    continue;
                }
                m_bau.set_offset(g, original->offset[0] - shift, original->offset[1]);
                m_bau.set_visible(g, true);
            }
            m_bau.set_graphic(gadget, ui::ware_sprite(m_gfx_ware, goods, ware), 0);
        };
        if (b->prod_kind == sim::prod::kWorkshop && b->ware != 0) {
            const std::int32_t shift = b->raw2_ware != 0 ? 0 : 36;
            if (b->raw2_ware != 0) {
                ware_icon(kChainFirst, b->raw2_ware, 0);
            }
            if (b->raw_ware != 0) {
                ware_icon(kChainFirst + 3, b->raw_ware, shift);
            }
            ware_icon(kChainFirst + 6, b->ware, shift);
        } else if (b->prod_kind > sim::prod::kWorkshop && b->prod_kind <= sim::prod::kFisher && b->ware != 0) {
            ware_icon(kChainFirst + 6, b->ware, 73);
        }
    }
}

// ---- Player status -------------------------------------------------------------------------------

namespace {

constexpr std::int32_t kInfoTitle = 57002;
constexpr std::int32_t kInfoArmsShadow = 57003;
constexpr std::int32_t kInfoArms = 57004;
constexpr std::int32_t kInfoBalanceIcon = 57025;
constexpr std::int32_t kInfoPoints = 57027;
constexpr std::int32_t kInfoRating = 57028;
constexpr std::array<std::int32_t, 3> kInfoLists = {57031, 57032, 57033};  // diplomacy, ships, cities
/// Open1602's own: the picture button that opens the window "Warenbilanz", between the ships and
/// diplomacy, and the question mark drawn over its crate.
constexpr std::int32_t kInfoGoods = 57040;
constexpr std::int32_t kInfoGoodsMark = 57041;
constexpr std::int32_t kInfoPress = 4;  ///< step to the pressed picture, as the other buttons'
/// Label gadget and its [GAME] line; the value is the gadget after it.
constexpr std::array<std::pair<std::int32_t, std::size_t>, 8> kInfoRows = {{
    {57005, 15},  // Einwohner
    {57008, 19},  // Steuererträge
    {57011, 18},  // Betriebskosten
    {57014, 72},  // Heereskosten
    {57017, 64},  // Verkaufserlöse
    {57020, 65},  // Einkaufskosten
    {57023, 80},  // Bilanz
    {57026, 82},  // Punkte
}};

}  // namespace

namespace {

/// INFO.GAD with a fourth picture button "Warenbilanz": a crate behind the question mark of
/// "Bewertung", as the ships' and cities' buttons show theirs. The row has no room for it, so the
/// other three move apart, their shadows overlapping a little.
assets::GadgetLayout with_goods_button(assets::GadgetLayout info) {
    constexpr std::array<std::int32_t, 3> kButtonX = {183, 62, 4};  // as kInfoLists
    for (std::size_t i = 0; i < kInfoLists.size(); ++i) {
        if (const auto at = info.index_of(kInfoLists[i])) {
            info.gadgets[*at].pos[0] = kButtonX[i];
        }
    }
    assets::Gadget crate;
    crate.id = kInfoGoods;
    crate.kind = assets::GadgetKind::Graphic;
    // The ship window's crate: the city window's casts a darker shadow than the buttons beside it.
    crate.gfx = info.constant("GFXSHIP").value_or(363) + 16;
    crate.press_offset = 1;
    crate.pos = {122, 683};  // the box takes the clicks on the question mark too
    crate.offset = {-1, -3};
    crate.size = {61, 62};
    assets::Gadget mark = crate;
    mark.id = kInfoGoodsMark;
    mark.no_select = true;
    mark.press_offset = kInfoPress;
    mark.gfx = info.constant("GFXINFO").value_or(597) + 3;
    mark.offset = {0, 14};
    info.gadgets.push_back(crate);
    info.gadgets.push_back(mark);
    return info;
}

}  // namespace

InfoPanel::InfoPanel(assets::GadgetLayout info, const assets::TextTable* texts)
    : m_panel(with_goods_button(std::move(info)), 1.0) {
    if (texts != nullptr) {
        m_game = texts->section("GAME");
    }
    const auto line = [&](std::size_t n) { return n < m_game.size() ? m_game[n] : std::string(); };
    m_panel.set_text(kInfoTitle, line(38));
    for (const auto& [gadget, text] : kInfoRows) {
        m_panel.set_text(gadget, line(text));
    }
    if (const assets::Gadget* g = m_panel.layout().find(kInfoArms)) {
        m_arms = g->gfx;
    }
    if (const assets::Gadget* g = m_panel.layout().find(kInfoBalanceIcon)) {
        m_balance_icon = g->gfx;
    }
}

void InfoPanel::set_points(std::int64_t points, bool rating) {
    m_panel.set_text(kInfoPoints, std::to_string(points));
    m_panel.set_inactive(kInfoRating, !rating);
    m_rating = rating;
}

std::optional<Selection::Kind> InfoPanel::mouse(std::int32_t x, std::int32_t y, bool down) {
    std::optional<Selection::Kind> list;
    for (const ui::PanelEvent& e : m_panel.mouse(x, y, down)) {
        if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kInfoLists[0]) {
            list = Selection::Kind::Diplomacy;
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kInfoLists[1]) {
            list = Selection::Kind::ShipList;
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kInfoLists[2]) {
            list = Selection::Kind::CityList;
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kInfoRating) {
            m_rating_clicked = true;
        } else if (e.kind == ui::PanelEvent::Kind::Clicked && e.id == kInfoGoods) {
            m_goods_clicked = true;
        }
    }
    // The question mark lights up with its crate while the button is held.
    m_panel.set_selected(kInfoGoodsMark, m_panel.held() == kInfoGoods);
    return list;
}

std::optional<std::string> InfoPanel::help(const std::vector<std::string>& leiste) const {
    const auto id = m_panel.hovered();
    if (!id) {
        return std::nullopt;
    }
    if (*id == kInfoGoods) {
        return ui::tr("stats.open_help");
    }
    std::size_t line = 0;
    switch (*id) {
        case 57028:
            if (!m_rating) {
                return ui::tr("info.rating_alone");  // why it is greyed
            }
            line = 217;
            break;
        case 57031:
            line = 216;
            break;
        case 57032:
            line = 214;
            break;
        case 57033:
            line = 215;
            break;
        default:
            return std::nullopt;
    }
    return line < leiste.size() ? std::optional<std::string>(leiste[line]) : std::nullopt;
}

void InfoPanel::refresh(const sim::PlayerFigures& f, const render::Banner* banner) {
    const std::array<std::int64_t, 7> values{f.inhabitants, f.taxes,     f.running_costs, f.military,
                                             f.sales,       f.purchases, f.balance};
    for (std::size_t i = 0; i < values.size(); ++i) {
        m_panel.set_text(kInfoRows[i].first + 1, std::to_string(values[i]));
    }
    // The coat of arms in the player's colour, the balance icon green or red.
    m_panel.set_visible(kInfoArms, banner != nullptr);
    m_panel.set_visible(kInfoArmsShadow, banner != nullptr);
    if (banner != nullptr) {
        const render::BannerArt arms = render::BannerArt::arms_at(m_arms);
        set_banner_graphic(m_panel, kInfoArms, arms, banner);
        set_banner_graphic(m_panel, kInfoArmsShadow, arms, banner);
    }
    m_panel.set_graphic(kInfoBalanceIcon, m_balance_icon + (f.balance < 0 ? 1 : 0), 0);
}

}  // namespace o1602::app
