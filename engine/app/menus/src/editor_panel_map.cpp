// SPDX-License-Identifier: GPL-3.0-or-later
// EditorPanel: the pages of islands, ground, objects and the size of the map.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

#include "editor_panel.hpp"
#include "editor_panel_parts.hpp"

#include "o1602/assets/game_data.hpp"
#include "o1602/sim/limits.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// The crops of an island's fertility, as the page "Fertility" offers them (bit ware - 45).
constexpr std::array<std::uint8_t, 6> kCropWares = {assets::ware::kTobaccoField, assets::ware::kSpiceField,
                                                    assets::ware::kSugarField,   assets::ware::kCottonField,
                                                    assets::ware::kWineField,    assets::ware::kCocoaField};

constexpr std::array<const char*, 6> kCropTexts = {"editor.crop.tobacco", "editor.crop.spices", "editor.crop.sugar",
                                                   "editor.crop.cotton",  "editor.crop.wine",   "editor.crop.cocoa"};

constexpr std::array<const char*, 3> kPlaceholderClimateTexts = {"editor.prop.north", "editor.prop.south",
                                                                 "editor.placeholder.by_place"};

constexpr std::array<const char*, 5> kIslandSizeTexts = {"editor.islands.size.0", "editor.islands.size.1",
                                                         "editor.islands.size.2", "editor.islands.size.3",
                                                         "editor.islands.size.4"};

/// How the selected island grows the crop `i` of kCropWares: 0 fully, 1 half, 2 not at all.
std::size_t crop_share(const EditorModel& model, std::size_t i) {
    const std::uint32_t bit = 1U << (kCropWares[i] - assets::ware::kCornField);
    if ((model.island_fertility & bit) != 0) {
        return 0;
    }
    return ((model.island_crops ^ model.island_swapped_crops) & bit) != 0 ? 1 : 2;
}

/// The steps of the page "Map size", and the sea it leaves around what the map holds when fitted.
/// The tools' names in the tool bar, the page's heading.
constexpr std::array<const char*, EditorTerrain::kTools> kTerrainToolTitles = {
    "editor.tool.brush", "editor.tool.land",    "editor.tool.water",   "editor.tool.coast", "editor.tool.random",
    "editor.tool.fill",  "editor.tool.replace", "editor.tool.pipette", "editor.tool.area",  "editor.tool.paste"};
/// By editor::BrushShape.
constexpr std::array<const char*, 3> kBrushShapeTexts = {"editor.terrain.shape.square", "editor.terrain.shape.round",
                                                         "editor.terrain.shape.diamond"};
constexpr std::array<const char*, EditorTerrain::kTools> kTerrainToolNotes = {
    "editor.terrain.note.brush",   "editor.terrain.note.land",    "editor.terrain.note.water",
    "editor.terrain.note.coast",   "editor.terrain.note.random",  "editor.terrain.note.fill",
    "editor.terrain.note.replace", "editor.terrain.note.pipette", "editor.terrain.note.select",
    "editor.terrain.note.paste"};
/// By editor::TerrainGroup.
constexpr std::array<const char*, 8> kTerrainGroupTexts = {"editor.terrain.group.ground", "editor.terrain.group.forest",
                                                           "editor.terrain.group.rock",   "editor.terrain.group.slope",
                                                           "editor.terrain.group.river",  "editor.terrain.group.beach",
                                                           "editor.terrain.group.coast",  "editor.terrain.group.sea"};
constexpr std::array<const char*, 4> kTerrainRotationTexts = {"editor.terrain.rotation.0", "editor.terrain.rotation.1",
                                                              "editor.terrain.rotation.2", "editor.terrain.rotation.3"};

constexpr std::array<const char*, EditorObjects::kTools> kObjectToolTitles = {
    "editor.tool.build",    "editor.tool.template", "editor.tool.ship",     "editor.tool.unit",
    "editor.tool.resource", "editor.tool.remove",   "editor.tool.territory"};
constexpr std::array<const char*, EditorObjects::kTools> kObjectToolNotes = {
    "editor.objects.note.build",    "editor.objects.note.template", "editor.objects.note.ship",
    "editor.objects.note.unit",     "editor.objects.note.resource", "editor.objects.note.remove",
    "editor.objects.note.territory"};
constexpr std::array<const char*, EditorObjects::kTools> kObjectPieceLabels = {
    "editor.objects.building", "editor.objects.template", "editor.objects.ship", "editor.objects.unit",
    "editor.objects.resource", "editor.objects.piece",    "editor.objects.brush"};

constexpr std::uint32_t kSizeStep = 50;
constexpr std::uint32_t kFitMargin = 8;

/// `value` a step larger or smaller, between `least` and the largest map.
std::uint32_t size_step(std::uint32_t value, std::uint32_t least, bool more) {
    const std::uint32_t v = more ? value + kSizeStep : (value > kSizeStep ? value - kSizeStep : 0);
    return std::clamp(v, std::max<std::uint32_t>(least, 1), sim::kMaxWorldSide);
}

/// A side as large as `used` with some sea, at a round number.
std::uint32_t fitted(std::uint32_t used) {
    const std::uint32_t v = (used + kFitMargin + 9) / 10 * 10;
    return std::min(v, sim::kMaxWorldSide);
}

/// The climates a new island may take: north, south and the packages'; a placeholder's: north,
/// south or by its place.
std::size_t climate_choices(const EditorModel& model, bool placeholder) {
    return placeholder ? kPlaceholderClimateTexts.size() : 2 + model.climates.size();
}

}  // namespace

void EditorPanel::layout_placing(const char* note_key, std::int32_t& y) {
    m_form.paragraph(Rect{m_x, y, m_w, 3 * 20}, ui::tr(note_key), Tone::Dim, 20);
    y += 3 * 20 + 4;
    m_form.button(kStopPlacing, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.cancel"));
    y += kButtonH + kGap;
}

void EditorPanel::layout_island_actions(const EditorModel& model, std::int32_t& y) {
    ui::Form& f = m_form;
    const std::int32_t half = (m_w - kGap) / 2;
    if (model.placing) {
        layout_placing("editor.islands.placing", y);
        return;
    }
    f.button(kMove, Rect{m_x, y, half, kButtonH}, ui::tr("editor.islands.move"));
    f.button(kRotate, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.islands.rotate"), model.island_free);
    y += kButtonH + kGap;
    f.button(kCopy, Rect{m_x, y, half, kButtonH}, ui::tr("editor.islands.copy"), model.island_free);
    f.button(kRemove, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.islands.remove"), model.island_free);
    y += kButtonH + kGap;
    f.button(kFertilityPage, Rect{m_x, y, half, kButtonH}, ui::tr("editor.fertility.edit"));
    f.button(kSaveIsland, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.islands.save"), model.island_free);
    y += kButtonH + kGap;
}

void EditorPanel::layout_placeholder_actions(const EditorModel& model, std::int32_t& y) {
    ui::Form& f = m_form;
    const std::int32_t half = (m_w - kGap) / 2;
    if (model.placing) {
        layout_placing("editor.placeholder.placing", y);
        return;
    }
    f.button(kMove, Rect{m_x, y, half, kButtonH}, ui::tr("editor.islands.move"));
    f.button(kRemove, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.islands.remove"));
    y += kButtonH + kGap;
    f.button(kPlaceAnother, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.placeholder.another"));
    y += kButtonH + kGap;
    f.cycle_button(kPlaceholderClimate, Rect{m_x, y, m_w, kButtonH},
                   ui::tr(kPlaceholderClimateTexts[model.placeholder_climate % kPlaceholderClimateTexts.size()]));
    y += kButtonH + kGap;
    f.cycle_button(kPlaceholderSize, Rect{m_x, y, m_w, kButtonH},
                   ui::tr(kIslandSizeTexts[model.placeholder_size % kIslandSizeTexts.size()]));
    y += kButtonH + kGap;
}

void EditorPanel::layout_fertility(const EditorModel& model) {
    if (!model.island) {
        layout_selection(model);  // the island is gone (undone, taken out)
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.fertility.title"), Align::Left, Tone::Heading);
    y += 28;
    f.label(Rect{m_x, y, m_w, kLine}, model.selection);
    y += kLine + 4;
    f.check(kRandomFertility, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.fertility.random"),
            model.island_random_fertility);
    y += kButtonH + kGap;
    for (std::size_t i = 0; i < kCropTexts.size(); ++i) {
        static constexpr std::array<const char*, 3> kShares = {"100", "50", "0"};
        f.cycle_button(kFirstCrop + static_cast<Id>(i), Rect{m_x, y, m_w, kButtonH},
                       ui::tr("editor.fertility.crop", {ui::tr(kCropTexts[i]), kShares[crop_share(model, i)]}),
                       !model.island_random_fertility);
        y += kButtonH + kGap;
    }
    constexpr std::int32_t kFertilityNote = 6 * 20;
    f.paragraph(Rect{m_x, y, m_w, kFertilityNote},
                ui::tr(model.island_random_fertility ? "editor.fertility.random_note" : "editor.fertility.note"),
                Tone::Dim, 20);
    y += kFertilityNote + 4;
    f.button(kSelectionPage, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.fertility.back"));
}

void EditorPanel::layout_terrain(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    const EditorTerrain& t = model.terrain;
    using Tool = EditorTerrain::Tool;
    // The tool chosen in the tool bar is the heading; its settings below it.
    f.label(Rect{m_x, y, m_w, 28},
            ui::tr(kTerrainToolTitles[static_cast<std::size_t>(t.tool) % kTerrainToolTitles.size()]), Align::Left,
            Tone::Heading);
    y += 28;
    // Each setting's name above its value, which takes the panel's width.
    const auto value = [&](Id id, const char* label, std::string text, bool enabled) {
        f.label(Rect{m_x, y, m_w, 18}, ui::tr(label), Align::Left, enabled ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(id, Rect{m_x, y, m_w, kButtonH}, std::move(text), enabled);
        y += kButtonH + 2;
    };
    std::string note = ui::tr(kTerrainToolNotes[static_cast<std::size_t>(t.tool)]);
    if (t.tool == Tool::Select || t.tool == Tool::Paste) {
        // The copy: what it holds, and copying, turning and mirroring it, in the place of the
        // four settings of the other tools.
        const bool copied = model.clip_width > 0 && model.clip_height > 0;
        f.label(Rect{m_x, y, m_w, 18},
                copied ? ui::tr("editor.terrain.copy_size", {count(model.clip_width), count(model.clip_height)})
                       : ui::tr("editor.terrain.no_copy"),
                Align::Left, copied ? Tone::Normal : Tone::Dim);
        y += 18;
        f.button(kTerrainCopy, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.terrain.copy"), model.terrain_selected);
        y += kButtonH + 4;
        f.button(kTerrainTurn, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.terrain.turn"), copied);
        y += kButtonH + 4;
        f.button(kTerrainMirror, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.terrain.mirror"), copied);
        y += kButtonH + 4;
        f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.terrain.paste_mode"), Align::Left,
                copied ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(kTerrainPasteWater, Rect{m_x, y, m_w, kButtonH},
                       ui::tr(t.paste_water ? "editor.terrain.paste_exact" : "editor.terrain.paste_land"), copied);
        y += kButtonH + 2;
        // As tall as the four settings.
        y += 4 * (18 + kButtonH + 2) - (2 * 18 + 3 * (kButtonH + 4) + kButtonH + 2);
    } else {
        const bool shaping = t.tool == Tool::Land || t.tool == Tool::Water || t.tool == Tool::Coast;
        const bool single = model.terrain_width == 1 && model.terrain_height == 1;
        const bool pieces = model.terrain_pieces > 0 && t.tool != Tool::Random && t.tool != Tool::Pipette && !shaping;
        // Only what the tool uses: the kind and piece for the tools that lay pieces.
        if (!shaping && t.tool != Tool::Pipette) {
            value(kTerrainGroup, "editor.terrain.group",
                  ui::tr(kTerrainGroupTexts[t.group % kTerrainGroupTexts.size()]), true);
        }
        if (t.tool == Tool::Brush || t.tool == Tool::Fill || t.tool == Tool::Replace) {
            std::string piece = ui::tr("editor.terrain.no_piece");
            if (model.terrain_pieces > 0) {
                piece = ui::tr("editor.terrain.piece_value",
                               {model.terrain_name.empty() ? count(model.terrain_id) : model.terrain_name,
                                count(t.piece + 1), count(model.terrain_pieces)});
            }
            value(kTerrainPiece, "editor.terrain.piece", std::move(piece), pieces);
            value(kTerrainRotation, "editor.terrain.rotation", ui::tr(kTerrainRotationTexts[t.rotation & 3U]),
                  pieces && model.terrain_turns);
        }
        // The brush: its size (smaller, slid, bigger) and its shape.
        if (t.tool == Tool::Random || shaping || t.tool == Tool::Brush) {
            const bool brush = t.tool != Tool::Brush || single;
            const std::size_t at = t.brush % kTerrainBrushes.size();
            const std::uint32_t side = kTerrainBrushes[at];
            const Tone tone = brush ? Tone::Normal : Tone::Dim;
            f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.terrain.brush"), Align::Left, tone);
            f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.size", {count(side), count(side)}), Align::Right, tone);
            y += 18;
            constexpr std::int32_t kStep = 30;
            f.button(kTerrainSmaller, Rect{m_x, y, kStep, kButtonH}, "-", brush && at > 0);
            f.slider(kTerrainSlider, Rect{m_x + kStep + 6, y, m_w - 2 * (kStep + 6), kButtonH},
                     static_cast<double>(at) / static_cast<double>(kTerrainBrushes.size() - 1), brush,
                     1.0 / static_cast<double>(kTerrainBrushes.size() - 1));
            f.button(kTerrainBigger, Rect{m_x + m_w - kStep, y, kStep, kButtonH}, "+",
                     brush && at + 1 < kTerrainBrushes.size());
            y += kButtonH + 2;
            if (t.tool != Tool::Brush || single) {
                value(kTerrainShape, "editor.terrain.shape",
                      ui::tr(kBrushShapeTexts[t.shape % kBrushShapeTexts.size()]), brush);
            }
        }
        if (t.tool == Tool::Land) {
            value(kTerrainOpenEdge, "editor.terrain.map_edge",
                  ui::tr(t.open_edge ? "editor.terrain.map_edge.open" : "editor.terrain.map_edge.coast"), true);
        }
        if (pieces && !single) {
            note = ui::tr("editor.terrain.note.large", {count(model.terrain_width), count(model.terrain_height)});
        }
    }
    // The tool's note, or in its place the notice of the last stroke (as tall as the panel is at
    // 1024 x 768: the back button stays below it).
    // The tools with few settings have room for a longer note (the smaller screens' font is wider).
    const bool few = t.tool == Tool::Land || t.tool == Tool::Water || t.tool == Tool::Coast || t.tool == Tool::Random ||
                     t.tool == Tool::Pipette;
    const std::int32_t note_h = (few ? 6 : 4) * 20;
    if (!model.notice.empty()) {
        f.paragraph(Rect{m_x, y, m_w, note_h}, model.notice, model.notice_is_error ? Tone::Warning : Tone::Dim, 20);
    } else {
        f.paragraph(Rect{m_x, y, m_w, note_h}, note, Tone::Dim, 20);
    }
    y += note_h + 4;
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_objects(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    const EditorObjects& o = model.objects;
    // The tool chosen in the tool bar is the heading; its settings below it.
    f.label(Rect{m_x, y, m_w, 28},
            ui::tr(kObjectToolTitles[static_cast<std::size_t>(o.tool) % kObjectToolTitles.size()]), Align::Left,
            Tone::Heading);
    y += 28;
    using Tool = EditorObjects::Tool;
    const bool build = o.tool == Tool::Build;
    // Ships and land units: the piece is their type, the rotation the way they face.
    const bool figure =
        o.tool == Tool::Template || o.tool == Tool::Ship || o.tool == Tool::Unit || o.tool == Tool::Resource;
    // Territory: the piece is the brush's size, the owner the city's.
    const bool territory = o.tool == Tool::Territory;
    // What is placed for an owner, turned.
    const bool owned = build || o.tool == Tool::Template || o.tool == Tool::Ship || o.tool == Tool::Unit;
    const std::size_t chosen = o.tool == Tool::Template   ? o.stamp
                               : o.tool == Tool::Ship     ? o.ship
                               : o.tool == Tool::Unit     ? o.unit
                               : o.tool == Tool::Resource ? o.resource
                               : territory                ? o.brush
                                                          : o.piece;
    const auto value = [&](Id id, const std::string& label, std::string text, bool enabled) {
        f.label(Rect{m_x, y, m_w, 18}, label, Align::Left, enabled ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(id, Rect{m_x, y, m_w, kButtonH}, std::move(text), enabled);
        y += kButtonH + 2;
    };
    value(kObjectsGroup, ui::tr("editor.objects.group"), model.object_group, build && model.object_groups > 0);
    // A name is long: its number goes on the label above it.
    const bool pieces = (build || figure || territory) && model.object_pieces > 0;
    std::string piece = ui::tr("editor.terrain.no_piece");
    const char* piece_label = kObjectPieceLabels[static_cast<std::size_t>(o.tool)];
    std::string label = ui::tr(piece_label, {"-", "-"});
    if (pieces) {
        piece = model.object_name;
        label = ui::tr(piece_label, {count(std::min(chosen, model.object_pieces - 1) + 1), count(model.object_pieces)});
    }
    value(kObjectsPiece, label, std::move(piece), pieces);
    value(kObjectsRotation, ui::tr("editor.objects.rotation"), ui::tr(kTerrainRotationTexts[o.rotation & 3U]),
          (build && model.object_turns) || (owned && !build));
    value(kObjectsOwner, ui::tr("editor.objects.owner"),
          model.object_ownerless    ? ui::tr("editor.objects.ownerless")
          : model.object_owners > 0 ? model.object_owner
                                    : ui::tr("editor.objects.no_owner"),
          (owned || territory) && model.object_owners > 0 && !model.object_ownerless);
    if (territory) {
        value(kObjectsTakeLand, ui::tr("editor.objects.left_button"),
              ui::tr(o.take_land ? "editor.objects.left_button.take" : "editor.objects.left_button.give"),
              model.object_owners > 0);
    }
    std::string note = ui::tr(kObjectToolNotes[static_cast<std::size_t>(o.tool)]);
    if (model.object_ownerless) {
        note = ui::tr("editor.objects.note.special");
    } else if ((owned || territory) && model.object_owners == 0) {
        note = ui::tr("editor.objects.note.no_players");
    } else if (build && model.object_neutral) {
        note = ui::tr("editor.objects.note.neutral");
    } else if (o.tool == Tool::Template && model.object_pieces == 0) {
        note = ui::tr("editor.objects.note.no_templates");
    }
    // The objects placed lately, one to a row (their names are long), as far as room is left
    // above the note and "Back".
    const std::int32_t bottom = m_top + m_height - 4;
    constexpr std::int32_t kRecentH = 26;
    const std::size_t recent = std::min(model.recent_objects.size(), kEditorRecent);
    if (recent > 0) {
        const std::int32_t room = bottom - y - (kButtonH + 4) - 3 * 20 - 18;
        const std::size_t rows = std::min(recent, static_cast<std::size_t>(std::max(0, room / kRecentH)));
        if (rows > 0) {
            f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.objects.recent"), Align::Left, Tone::Normal);
            y += 18;
            for (std::size_t i = 0; i < rows; ++i) {
                f.button(kRecent + static_cast<Id>(i),
                         Rect{m_x, y + static_cast<std::int32_t>(i) * kRecentH, m_w, kRecentH - 2},
                         model.recent_objects[i].name);
            }
            y += static_cast<std::int32_t>(rows) * kRecentH + 2;
        }
    }
    const std::int32_t kObjectsNote = std::clamp(bottom - y - (kButtonH + 4), 3 * 20, 4 * 20);
    if (!model.object_hover.empty()) {
        // Why a click where the mouse is would not place, in full (the status line is short).
        f.paragraph(Rect{m_x, y, m_w, kObjectsNote}, model.object_hover, Tone::Warning, 20);
    } else if (!model.notice.empty()) {
        f.paragraph(Rect{m_x, y, m_w, kObjectsNote}, model.notice, model.notice_is_error ? Tone::Warning : Tone::Dim,
                    20);
    } else {
        f.paragraph(Rect{m_x, y, m_w, kObjectsNote}, note, Tone::Dim, 20);
    }
    y += kObjectsNote + 4;
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_islands(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.islands.title"), Align::Left, Tone::Heading);
    y += 28;
    const auto value = [&](Id id, const char* label, std::string text) {
        f.label(Rect{m_x, y, m_w, kLine}, ui::tr(label));
        y += kLine;
        f.cycle_button(id, Rect{m_x, y, m_w, kButtonH}, std::move(text));
        y += kButtonH + kGap;
    };
    if (!model.has_plan) {
        m_island.placeholder = false;
    }
    value(kShape, "editor.islands.shape",
          ui::tr(m_island.placeholder ? "editor.islands.shape.placeholder"
                 : m_island.own_shape ? "editor.islands.shape.own"
                                      : "editor.islands.shape.template"));
    if (m_island.climate >= climate_choices(model, m_island.placeholder)) {
        m_island.climate = 0;  // a package's climate the world does not know (any more)
    }
    value(kClimate, "editor.islands.climate",
          m_island.placeholder    ? ui::tr(kPlaceholderClimateTexts[m_island.climate])
          : m_island.climate >= 2 ? model.climates[m_island.climate - 2U]
          : m_island.climate == 0 ? ui::tr("editor.prop.north")
                                  : ui::tr("editor.prop.south"));
    value(kIslandSize, "editor.islands.size", ui::tr(kIslandSizeTexts[m_island.size % kIslandSizeTexts.size()]));
    f.button(kOtherIsland, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.islands.other"),
             !model.placing && !m_island.placeholder);
    y += kButtonH + kGap;
    if (!m_island.own_shape && !m_island.placeholder && !model.island_template.empty()) {
        f.label(Rect{m_x, y, m_w, kLine}, model.island_template, Align::Left, Tone::Dim);
        y += kLine + 2;
    }
    f.button(kPlace, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.islands.place"), !model.placing);
    y += kButtonH + kGap;
    f.button(kLoadIsland, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.islands.load"), !model.placing);
    y += kButtonH + kGap;
    // The note where its three lines fit above the buttons below: a sentence cut reads wrong.
    const std::int32_t below = (model.placing ? 2 : 1) * (kButtonH + kGap) + 4;
    constexpr std::int32_t note = 3 * 20;
    if (m_top + m_height - 4 - below - y >= note) {
        f.paragraph(Rect{m_x, y, m_w, note},
                    ui::tr(!model.placing         ? "editor.islands.note"
                           : m_island.placeholder ? "editor.placeholder.placing"
                                                  : "editor.islands.placing"),
                    Tone::Dim, 20);
        y += note + 4;
    }
    if (model.placing) {
        f.button(kStopPlacing, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.cancel"));
        y += kButtonH + kGap;
    }
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_world_size(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.world_size.title"), Align::Left, Tone::Heading);
    y += 28;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.world_size.now"),
            ui::tr("editor.size", {count(model.width), count(model.height)}), Tone::Dim);
    y += kLine;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.world_size.new"),
            ui::tr("editor.size", {count(m_size_width), count(m_size_height)}));
    y += kLine + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    const auto side = [&](const char* label, Id less, Id more, std::uint32_t value, std::uint32_t used) {
        f.label(Rect{m_x, y, m_w, kLine}, ui::tr(label));
        y += kLine;
        f.button(less, Rect{m_x, y, half, kButtonH}, ui::tr("editor.world_size.less", {count(kSizeStep)}),
                 value > std::max<std::uint32_t>(used, 1));
        f.button(more, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.world_size.more", {count(kSizeStep)}),
                 value < sim::kMaxWorldSide);
        y += kButtonH + kGap;
    };
    side("editor.world_size.width", kWidthLess, kWidthMore, m_size_width, model.used_width);
    side("editor.world_size.height", kHeightLess, kHeightMore, m_size_height, model.used_height);
    f.button(kFitSize, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.world_size.fit"));
    y += kButtonH + kGap;
    constexpr std::int32_t kSizeNote = 4 * 20;
    f.paragraph(Rect{m_x, y, m_w, kSizeNote}, ui::tr("editor.world_size.note"), Tone::Dim, 20);
    y += kSizeNote + 4;
    const bool changed = m_size_width != model.width || m_size_height != model.height;
    f.button(kApplySize, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.world_size.apply"), changed);
    y += kButtonH + kGap;
    f.button(kCancel, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.cancel"));
}

std::optional<EditorRequest> EditorPanel::press_map(Id id, const EditorModel& model, bool forward, bool& known) {
    switch (id) {
        case kIslandPage:
            m_page = Page::Islands;
            return std::nullopt;
        case kShape: {
            // Template, own shape, placeholder (with a plan): forward or back.
            const std::size_t shapes = model.has_plan ? 3 : 2;
            const std::size_t now = m_island.placeholder ? 2 : m_island.own_shape ? 1 : 0;
            const std::size_t next = step(std::min(now, shapes - 1), shapes, forward);
            if (m_island.climate >= 2 && m_island.placeholder != (next == 2)) {
                m_island.climate = 0;  // "by its place" and the packages' climates share the numbers
            }
            m_island.own_shape = next == 1;
            m_island.placeholder = next == 2;
            return std::nullopt;
        }
        case kClimate:
            m_island.climate = static_cast<std::uint8_t>(
                step(m_island.climate, climate_choices(model, m_island.placeholder), forward));
            return std::nullopt;
        case kIslandSize:
            m_island.size = static_cast<std::uint8_t>(step(m_island.size, kIslandSizeTexts.size(), forward));
            return std::nullopt;
        case kOtherIsland:
            // The next template in turn (EditorModel::island_template says which), or another shape.
            m_island.seed = m_island.own_shape ? next_seed(m_island.seed) : m_island.seed + 1;
            return std::nullopt;
        case kPlace: {
            EditorRequest r{EditorRequest::Kind::PlaceIsland};
            r.island = m_island;
            return r;
        }
        case kPlaceAnother: {
            if (!model.placeholder) {
                return std::nullopt;
            }
            EditorRequest r{EditorRequest::Kind::PlaceIsland};
            r.island.placeholder = true;
            r.island.climate = model.placeholder_climate;
            r.island.size = model.placeholder_size;
            return r;
        }
        case kPlaceholderClimate:
        case kPlaceholderSize: {
            if (!model.placeholder) {
                return std::nullopt;
            }
            EditorRequest r{EditorRequest::Kind::ChangePlaceholder, *model.placeholder};
            r.island.climate = model.placeholder_climate;
            r.island.size = model.placeholder_size;
            if (id == kPlaceholderClimate) {
                r.island.climate =
                    static_cast<std::uint8_t>(step(r.island.climate, kPlaceholderClimateTexts.size(), forward));
            } else {
                r.island.size = static_cast<std::uint8_t>(step(r.island.size, kIslandSizeTexts.size(), forward));
            }
            return r;
        }
        case kMove:
        case kRemove:
            if (model.placeholder && !model.island) {
                return EditorRequest{
                    id == kMove ? EditorRequest::Kind::MovePlaceholder : EditorRequest::Kind::RemovePlaceholder,
                    *model.placeholder};
            }
            [[fallthrough]];
        case kRotate:
        case kCopy: {
            if (model.ship && !model.island) {
                return EditorRequest{id == kCopy ? EditorRequest::Kind::CopyShip : EditorRequest::Kind::MoveShip};
            }
            if (!model.island) {
                return std::nullopt;
            }
            using Kind = EditorRequest::Kind;
            EditorRequest r{id == kMove     ? Kind::MoveIsland
                            : id == kRotate ? Kind::RotateIsland
                            : id == kCopy   ? Kind::CopyIsland
                                            : Kind::RemoveIsland};
            r.index = *model.island;
            return r;
        }
        case kStopPlacing:
            return EditorRequest{EditorRequest::Kind::StopPlacing};
        case kSaveIsland:
            if (!model.island) {
                return std::nullopt;
            }
            return EditorRequest{EditorRequest::Kind::SaveIsland, *model.island};
        case kLoadIsland:
            m_page = Page::IslandFiles;
            m_first = 0;
            return EditorRequest{EditorRequest::Kind::ListIslandFiles};
        case kFertilityPage:
            if (model.island) {
                m_page = Page::Fertility;
            }
            return std::nullopt;
        case kSelectionPage:
            m_page = Page::Selection;
            return std::nullopt;
        case kTerrainPage:
            m_page = Page::Terrain;
            return std::nullopt;
        case kObjectsPage:
            m_page = Page::Objects;
            return std::nullopt;
        case kObjectsTool:
        case kObjectsGroup:
        case kObjectsPiece:
        case kObjectsRotation:
        case kObjectsOwner:
        case kObjectsTakeLand: {
            EditorRequest r{EditorRequest::Kind::Objects};
            EditorObjects& o = r.objects;
            o = model.objects;
            if (id == kObjectsTool) {
                o.tool = static_cast<EditorObjects::Tool>(
                    step(static_cast<std::size_t>(o.tool), EditorObjects::kTools, forward));
            } else if (id == kObjectsGroup) {
                o.group = model.object_groups > 0 ? step(o.group, model.object_groups, forward) : 0;
                o.piece = 0;
                o.rotation = 0;
            } else if (id == kObjectsPiece) {
                using Tool = EditorObjects::Tool;
                std::size_t& chosen = o.tool == Tool::Template    ? o.stamp
                                      : o.tool == Tool::Ship      ? o.ship
                                      : o.tool == Tool::Unit      ? o.unit
                                      : o.tool == Tool::Resource  ? o.resource
                                      : o.tool == Tool::Territory ? o.brush
                                                                  : o.piece;
                chosen = model.object_pieces > 0 ? step(chosen, model.object_pieces, forward) : 0;
                if (o.tool == Tool::Build) {
                    o.rotation = 0;
                }
            } else if (id == kObjectsRotation) {
                o.rotation = static_cast<std::uint8_t>(step(o.rotation, 4, forward));
            } else if (id == kObjectsTakeLand) {
                o.take_land = !o.take_land;
            } else {
                o.owner = model.object_owners > 0 ? step(o.owner, model.object_owners, forward) : 0;
            }
            return r;
        }
        case kTerrainCopy:
            return EditorRequest{EditorRequest::Kind::TerrainCopy};
        case kTerrainTurn:
            return EditorRequest{EditorRequest::Kind::TerrainTurn};
        case kTerrainMirror:
            return EditorRequest{EditorRequest::Kind::TerrainMirror};
        case kTerrainTool:
        case kTerrainGroup:
        case kTerrainPiece:
        case kTerrainRotation:
        case kTerrainBrush:
        case kTerrainSmaller:
        case kTerrainBigger:
        case kTerrainShape:
        case kTerrainPasteWater:
        case kTerrainOpenEdge:
        case kTerrainSlider: {
            EditorRequest r{EditorRequest::Kind::Terrain};
            EditorTerrain& t = r.terrain;
            t = model.terrain;
            if (id == kTerrainTool) {
                t.tool = static_cast<EditorTerrain::Tool>(
                    step(static_cast<std::size_t>(t.tool), EditorTerrain::kTools, forward));
            } else if (id == kTerrainGroup) {
                t.group = static_cast<std::uint8_t>(step(t.group, kTerrainGroupTexts.size(), forward));
                t.piece = 0;
                t.rotation = 0;
            } else if (id == kTerrainPiece) {
                t.piece = model.terrain_pieces > 0 ? step(t.piece, model.terrain_pieces, forward) : 0;
                t.rotation = 0;
            } else if (id == kTerrainRotation) {
                t.rotation = static_cast<std::uint8_t>(step(t.rotation, 4, forward));
            } else if (id == kTerrainSmaller) {
                t.brush = static_cast<std::uint8_t>(t.brush > 0 ? t.brush - 1 : 0);
            } else if (id == kTerrainBigger) {
                t.brush = static_cast<std::uint8_t>(std::min<std::size_t>(t.brush + 1U, kTerrainBrushes.size() - 1));
            } else if (id == kTerrainPasteWater) {
                t.paste_water = !t.paste_water;
            } else if (id == kTerrainOpenEdge) {
                t.open_edge = !t.open_edge;
            } else if (id == kTerrainShape) {
                t.shape = static_cast<std::uint8_t>(step(t.shape, kBrushShapeTexts.size(), forward));
            } else if (id == kTerrainSlider) {
                // Let go: the nearest size.
                const double last = static_cast<double>(kTerrainBrushes.size() - 1);
                t.brush = static_cast<std::uint8_t>(std::lround(std::clamp(m_form.slid_to(), 0.0, 1.0) * last));
            } else {
                t.brush = static_cast<std::uint8_t>(step(t.brush, kTerrainBrushes.size(), forward));
            }
            return r;
        }
        case kWorldSizePage:
            m_page = Page::WorldSize;
            m_size_width = model.width;
            m_size_height = model.height;
            return std::nullopt;
        case kWidthLess:
        case kWidthMore:
            m_size_width = size_step(m_size_width, model.used_width, id == kWidthMore);
            return std::nullopt;
        case kHeightLess:
        case kHeightMore:
            m_size_height = size_step(m_size_height, model.used_height, id == kHeightMore);
            return std::nullopt;
        case kFitSize:
            m_size_width = fitted(model.used_width);
            m_size_height = fitted(model.used_height);
            return std::nullopt;
        case kApplySize: {
            EditorRequest r{EditorRequest::Kind::ResizeWorld};
            r.width = m_size_width;
            r.height = m_size_height;
            return r;
        }
        default:
            break;
    }
    if (id >= kRecent && id < kRecent + static_cast<Id>(kEditorRecent)) {
        // The object placed lately back in hand, for the owner chosen now.
        const auto i = static_cast<std::size_t>(id - kRecent);
        if (i >= model.recent_objects.size()) {
            return std::nullopt;
        }
        EditorRequest r{EditorRequest::Kind::Objects};
        r.objects = model.recent_objects[i].objects;
        r.objects.owner = model.objects.owner;
        m_page = Page::Objects;
        return r;
    }
    if (id == kRandomFertility) {
        if (!model.island) {
            return std::nullopt;
        }
        EditorRequest r{EditorRequest::Kind::SetRandomFertility};
        r.index = *model.island;
        r.fertility = model.island_random_fertility ? 0U : 1U;
        return r;
    }
    if (id >= kFirstCrop && id < kFirstCrop + static_cast<Id>(kCropTexts.size())) {
        if (!model.island || model.island_random_fertility) {
            return std::nullopt;
        }
        const auto i = static_cast<std::size_t>(id - kFirstCrop);
        EditorRequest r{EditorRequest::Kind::SetFertility};
        r.index = *model.island;
        const std::uint32_t bit = 1U << (kCropWares[i] - assets::ware::kCornField);
        const std::size_t share = step(crop_share(model, i), 3, forward);
        r.fertility = share == 0 ? model.island_fertility | bit : model.island_fertility & ~bit;
        // Only what differs from the climate is marked: half where it grows nothing, and the reverse.
        const bool swapped = share != 0 && (share == 1) != ((model.island_crops & bit) != 0);
        r.swapped_crops = swapped ? model.island_swapped_crops | bit : model.island_swapped_crops & ~bit;
        return r;
    }
    known = false;
    return std::nullopt;
}

}  // namespace o1602::app
