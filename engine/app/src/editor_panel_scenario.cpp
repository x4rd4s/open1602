// SPDX-License-Identifier: GPL-3.0-or-later
// EditorPanel: rules, random elements, missions, markers, the script, packages and the campaign.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

#include "editor_panel.hpp"
#include "editor_panel_parts.hpp"

#include "o1602/assets/package_scenarios.hpp"
#include "o1602/sim/limits.hpp"
#include "o1602/sim/scenario_data.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

constexpr std::size_t kMissionTabs = 16;  ///< the most missions (editor::kMaxMissions)

}  // namespace

void EditorPanel::layout_markers(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.markers.title"), Align::Left, Tone::Heading);
    y += 30;
    // The note as tall as it wraps (at least three lines, so that the list stays in place).
    const std::string& note = ui::tr("editor.markers.note");
    const auto note_lines =
        std::max<std::int32_t>(3, static_cast<std::int32_t>(ui::paragraph_lines(m_font, note, m_w).size()));
    f.paragraph(Rect{m_x, y, m_w, note_lines * 20}, note, Tone::Dim, 20);
    y += note_lines * 20 + 4;
    const std::size_t n = model.markers.size();
    if (n == 0) {
        f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.markers.none"), Align::Left, Tone::Dim);
        y += kLine + kGap;
    } else {
        // Pages of whole rows, the last with what is left; as tall as a full one, so that the
        // buttons below stay where they are from page to page.
        m_first = std::min(m_first, (n - 1) / kRows * kRows);
        if (model.marker != m_shown_marker && model.marker && *model.marker < n) {
            // Another marker chosen (one placed, one brought back): its page.
            m_first = *model.marker / kRows * kRows;
        }
        m_shown_marker = model.marker;
        const std::int32_t top = y;
        for (std::size_t i = m_first; i < n && i < m_first + kRows; ++i) {
            const auto row = static_cast<Id>(i - m_first);
            f.row(kFirstRow + row, Rect{m_x, y, m_w, kRowH - 2}, model.marker == i);
            f.label(Rect{m_x + 4, y, m_w - 8, kRowH - 2}, model.markers[i].name);
            y += kRowH;
        }
        if (n > kRows) {
            y = top + static_cast<std::int32_t>(kRows) * kRowH + 4;
            const std::int32_t half = (m_w - kGap) / 2;
            f.button(kPrevious, Rect{m_x, y, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
            f.button(kNext, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.next"), m_first + kRows < n);
            y += kButtonH;
        }
        y += kGap;
    }
    const bool chosen = model.marker && *model.marker < n;
    if (chosen) {
        // Where the selected marker lies: a line of its own, the list has the names only.
        f.label(Rect{m_x, y, m_w, kLine}, model.markers[*model.marker].place, Align::Left, Tone::Dim);
        y += kLine + 2;
    }
    f.button(kMarkerRename, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.markers.rename"), chosen);
    y += kButtonH + kGap;
    f.button(kMarkerRemove, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.markers.remove"), chosen);
    y += kButtonH + kGap;
    // Open1602: a point a player's ships may start at, when the scenario draws its start places.
    const bool point = chosen && model.markers[*model.marker].point;
    f.button(kMarkerShipStart, Rect{m_x, y, m_w, kButtonH},
             ui::tr(point && model.markers[*model.marker].ship_start ? "editor.markers.ship_start_is"
                                                                     : "editor.markers.ship_start"),
             point && !model.markers[*model.marker].ship_start);
    offer_tip(Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.markers.ship_start.tip"));
    y += kButtonH + kGap;
    const std::int32_t bottom = m_top + m_height - 4;
    if (!model.notice.empty() && bottom - y - 2 >= 2 * 20) {
        f.paragraph(Rect{m_x, y + 2, m_w, std::max(0, bottom - y - 2)}, model.notice,
                    model.notice_is_error ? Tone::Warning : Tone::Dim, 20);
    }
}

void EditorPanel::layout_marker_name(const EditorModel& model) {
    if (!model.marker || *model.marker >= model.markers.size()) {
        m_page = Page::Markers;  // the marker is gone (undone)
        layout_markers(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.markers.rename_title"), Align::Left, Tone::Heading);
    y += 34;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    const bool valid = sim::valid_marker_name(m_text);
    f.paragraph(Rect{m_x, y, m_w, 3 * 20}, ui::tr("editor.markers.name_rule"), valid ? Tone::Dim : Tone::Warning, 20);
    y += 3 * 20 + kGap;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename_ok"), valid);
    f.button(kMarkerBack, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_script(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.script.title"), Align::Left, Tone::Heading);
    y += 34;
    const bool has = model.script_bytes > 0;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.script.size"),
            has ? ui::tr("editor.script.lines", {count(model.script_lines), count((model.script_bytes + 1023) / 1024)})
                : ui::tr("editor.script.none"),
            Tone::Dim);
    y += kLine;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.script.file"),
            model.script_file.empty() ? std::string("-") : model.script_file, Tone::Dim);
    y += kLine + 4;
    if (has) {
        const bool fine = model.script_problem.empty();
        f.paragraph(Rect{m_x, y, m_w, 3 * 20},
                    fine ? ui::tr("editor.script.fine") : ui::tr("editor.script.problem", {model.script_problem}),
                    fine ? Tone::Dim : Tone::Warning, 20);
        y += 3 * 20 + 4;
    }
    f.paragraph(Rect{m_x, y, m_w, 4 * 20}, ui::tr("editor.script.note"), Tone::Dim, 20);
    y += 4 * 20 + kGap;
    const std::int32_t third = (m_w - 2 * kGap) / 3;
    f.button(kScriptLoad, Rect{m_x, y, third, kButtonH}, ui::tr("editor.script.load"));
    f.button(kScriptReload, Rect{m_x + third + kGap, y, third, kButtonH}, ui::tr("editor.script.reload"),
             model.script_reload);
    f.button(kScriptRemove, Rect{m_x + 2 * (third + kGap), y, third, kButtonH}, ui::tr("editor.script.remove"), has);
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

void EditorPanel::layout_rules(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.rules.title"), Align::Left, Tone::Heading);
    y += 28;
    f.cycle_button(kRulesOwn, Rect{m_x, y, m_w, kButtonH},
                   ui::tr(model.rules_own ? "editor.rules.own" : "editor.rules.players"));
    y += kButtonH + kGap;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kRulesOriginal, Rect{m_x, y, half, kButtonH}, ui::tr("editor.rules.original"), true,
             model.rules_own && model.rules_original);
    f.button(kRulesOpen1602, Rect{m_x + half + kGap, y, m_w - half - kGap, kButtonH}, ui::tr("editor.rules.open1602"));
    y += kButtonH + kGap;
    f.button(kRandomPage, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.random.edit"), model.has_plan);
    y += kButtonH + kGap;
    // As many settings as fit above the pages' buttons and the way back.
    constexpr std::int32_t kRuleH = 18 + kButtonH + 2;
    const std::int32_t bottom = m_top + m_height - 4 - 2 * (kButtonH + kGap);
    const std::size_t n = model.rules.size();
    const auto fit = static_cast<std::size_t>(std::max<std::int32_t>(1, (bottom - y) / kRuleH));
    m_page_rows = std::min<std::size_t>(fit, 20);
    // Pages of whole rows: the last shows what is left, nothing twice.
    m_first = n == 0 ? 0 : std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const EditorRule& r = model.rules[m_first + row];
        const bool on = model.rules_own && r.enabled;
        f.label(Rect{m_x, y, m_w, 18}, r.label, Align::Left, on ? Tone::Normal : Tone::Dim);
        y += 18;
        f.cycle_button(kFirstRow + static_cast<Id>(row), Rect{m_x, y, m_w, kButtonH}, r.value, on);
        y += kButtonH + 2;
    }
    y = std::max(y + 4, bottom);
    f.button(kPrevious, Rect{m_x, y, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
    f.button(kNext, Rect{m_x + half + kGap, y, m_w - half - kGap, kButtonH}, ui::tr("editor.next"),
             m_first + m_page_rows < n);
    y += kButtonH + kGap;
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_random(const EditorModel& model) {
    if (!model.has_plan) {
        m_page = Page::Rules;
        layout_rules(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.random.title"), Align::Left, Tone::Heading);
    y += 28;
    f.paragraph(Rect{m_x, y, m_w, 2 * 20}, ui::tr("editor.random.note"), Tone::Dim, 20,
                ui::tr("editor.random.note_short"));
    y += 2 * 20 + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    constexpr std::int32_t kEntryH = 18 + kButtonH + 2;
    const std::int32_t bottom = m_top + m_height - 4 - 3 * (kButtonH + kGap);
    const std::size_t n = model.randoms.size();
    const auto fit = static_cast<std::size_t>(std::max<std::int32_t>(1, (bottom - y) / kEntryH));
    m_page_rows = std::min<std::size_t>(fit, 20);
    m_first = n == 0 ? 0 : std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const EditorRandom& r = model.randoms[m_first + row];
        f.label(Rect{m_x, y, m_w, 18}, r.label);
        y += 18;
        f.cycle_button(kFirstRow + static_cast<Id>(row), Rect{m_x, y, m_w, kButtonH},
                       ui::tr("editor.random.value", {count(r.random), count(r.fixed)}));
        y += kButtonH + 2;
    }
    y = std::max(y + 4, bottom);
    f.button(kPrevious, Rect{m_x, y, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
    f.button(kNext, Rect{m_x + half + kGap, y, m_w - half - kGap, kButtonH}, ui::tr("editor.next"),
             m_first + m_page_rows < n);
    y += kButtonH + kGap;
    f.button(kRandomRoll, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.random.roll"));
    y += kButtonH + kGap;
    f.button(kRandomBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.random.back"));
}

void EditorPanel::layout_preview(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.preview.title"), Align::Left, Tone::Heading);
    y += 28;
    f.label(Rect{m_x, y, m_w, kLine},
            ui::tr("editor.preview.roll", {count(model.preview_roll), count(model.preview_islands)}));
    y += kLine + 4;
    f.paragraph(Rect{m_x, y, m_w, kNote}, ui::tr("editor.preview.note"), Tone::Dim, 20,
                ui::tr("editor.preview.note_short"));
    y += kNote + kGap;
    f.button(kRandomRoll, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.preview.again"));
    y += kButtonH + kGap;
    f.button(kPreviewEnd, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.preview.back"));
}

void EditorPanel::layout_settings_grid(const EditorModel& model, bool rules) {
    if (!rules && !model.has_plan) {
        m_page = Page::Rules;
        layout_settings_grid(model, true);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr(rules ? "editor.rules.title" : "editor.random.title"), Align::Left,
            Tone::Heading);
    y += 30;
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    if (rules) {
        // Whose settings, the two presets and the plan's random elements in one row.
        // Whose rules takes two fifths, its name being the longest.
        const std::int32_t fifth = (m_w - 3 * kGap) / 5;
        const std::int32_t own = m_w - 3 * kGap - 3 * fifth;
        f.cycle_button(kRulesOwn, Rect{m_x, y, own, kButtonH},
                       ui::tr(model.rules_own ? "editor.rules.own" : "editor.rules.players"));
        std::int32_t bx = m_x + own + kGap;
        f.button(kRulesOriginal, Rect{bx, y, fifth, kButtonH}, ui::tr("editor.rules.original"), true,
                 model.rules_own && model.rules_original);
        bx += fifth + kGap;
        f.button(kRulesOpen1602, Rect{bx, y, fifth, kButtonH}, ui::tr("editor.rules.open1602"));
        bx += fifth + kGap;
        f.button(kRandomPage, Rect{bx, y, fifth, kButtonH}, ui::tr("editor.random.edit"), model.has_plan);
        y += kButtonH + kGap + 4;
    } else {
        f.paragraph(Rect{m_x, y, m_w, 20}, ui::tr("editor.random.note_short"), Tone::Dim, 20);
        y += 24;
    }
    // Two columns of settings, each a label and its value beside it; the rest on pages.
    constexpr std::int32_t kRow = kButtonH + 4;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t bottom = foot - kGap;
    const std::int32_t column = (m_w - 2 * kGap) / 2;
    const std::int32_t label = column * 55 / 100;
    const auto per_column = static_cast<std::size_t>(std::max(1, (bottom - y) / kRow));
    const std::size_t n = rules ? model.rules.size() : model.randoms.size();
    m_page_rows = std::min<std::size_t>(2 * per_column, 20);
    m_first = n == 0 ? 0 : std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    const std::size_t rows = (m_page_rows + 1) / 2;
    for (std::size_t k = 0; k < m_page_rows && m_first + k < n; ++k) {
        const std::int32_t cx = m_x + static_cast<std::int32_t>(k / rows) * (column + 2 * kGap);
        const std::int32_t cy = y + static_cast<std::int32_t>(k % rows) * kRow;
        const Id id = kFirstRow + static_cast<Id>(k);
        if (rules) {
            const EditorRule& r = model.rules[m_first + k];
            const bool on = model.rules_own && r.enabled;
            f.label(Rect{cx, cy, label - kGap, kButtonH}, r.label, Align::Left, on ? Tone::Normal : Tone::Dim);
            f.cycle_button(id, Rect{cx + label, cy, column - label, kButtonH}, r.value, on);
            offer_tip(Rect{cx, cy, column, kButtonH}, r.tip);
        } else {
            const EditorRandom& r = model.randoms[m_first + k];
            f.label(Rect{cx, cy, label - kGap, kButtonH}, r.label);
            f.cycle_button(id, Rect{cx + label, cy, column - label, kButtonH},
                           ui::tr("editor.random.value", {count(r.random), count(r.fixed)}));
        }
    }
    // The foot: the pages, the dice preview or the way back to the rules, and closing.
    const std::int32_t eighth = (quarter - kGap) / 2;
    if (n > m_page_rows) {
        f.button(kPrevious, Rect{m_x, foot, eighth, kButtonH}, "<", m_first > 0);
        f.button(kNext, Rect{m_x + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">",
                 m_first + m_page_rows < n);
    }
    if (!rules) {
        f.button(kRandomBack, Rect{m_x + quarter + kGap, foot, quarter, kButtonH}, ui::tr("editor.random.back"));
        f.button(kRandomRoll, Rect{m_x + 2 * (quarter + kGap), foot, quarter, kButtonH}, ui::tr("editor.random.roll"));
    }
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

void EditorPanel::layout_goals(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.goals.title"), Align::Left, Tone::Heading);
    y += 30;
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::size_t n = model.missions.size();
    m_mission = n == 0 ? 0 : std::min(m_mission, n - 1);
    // The missions as tabs, then a new one and taking the one shown away.
    {
        const std::int32_t tools = 2 * (quarter / 2 + kGap);
        const std::int32_t tab = 110;
        const auto fit = static_cast<std::size_t>(std::max(1, (m_w - tools + kGap) / (tab + kGap)));
        const std::size_t first = m_mission >= fit ? m_mission + 1 - fit : 0;
        std::int32_t x = m_x;
        for (std::size_t i = first; i < n && i < first + fit; ++i) {
            f.button(kMissionTab + static_cast<Id>(i), Rect{x, y, tab, kButtonH},
                     ui::tr("editor.goals.mission", {count(i + 1)}), true, i == m_mission);
            x += tab + kGap;
        }
        const std::int32_t small = quarter / 2;
        f.button(kMissionAdd, Rect{m_x + m_w - 2 * small - kGap, y, small, kButtonH}, "+", n < model.max_missions);
        f.button(kMissionRemove, Rect{m_x + m_w - small, y, small, kButtonH}, "-", n > 0);
        y += kButtonH + kGap;
    }
    if (n == 0) {
        f.paragraph(Rect{m_x, y, m_w, 4 * 20}, ui::tr("editor.goals.none"), Tone::Dim, 20);
        f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
        return;
    }
    const EditorMission& mission = model.missions[m_mission];
    // Who holds it: a switch for each player.
    f.label(Rect{m_x, y, m_w, 20}, ui::tr("editor.goals.holders"), Align::Left, Tone::Normal);
    y += 20;
    {
        const std::size_t slots = std::min(model.player_slots.size(), mission.holders.size());
        const std::size_t per_row = m_w >= 600 ? 6 : 3;
        const std::int32_t w =
            (m_w - static_cast<std::int32_t>(per_row - 1) * kGap) / static_cast<std::int32_t>(per_row);
        for (std::size_t i = 0; i < slots; ++i) {
            const auto col = static_cast<std::int32_t>(i % per_row);
            const auto row = static_cast<std::int32_t>(i / per_row);
            // Its own name, else its colour, as the players' table names it.
            const EditorPlayer& p = model.player_slots[i];
            f.button(kMissionHolder + static_cast<Id>(i),
                     Rect{m_x + col * (w + kGap), y + row * (kButtonH + 2), w, kButtonH}, p.name, true,
                     mission.holders[i]);
        }
        const auto rows = static_cast<std::int32_t>((slots + per_row - 1) / per_row);
        y += rows * (kButtonH + 2) + kGap;
    }
    // Its text, shortened, and the way to change it.
    {
        const std::int32_t button = quarter;
        std::string text = mission.text;
        std::replace(text.begin(), text.end(), '\n', ' ');
        f.label(Rect{m_x, y, m_w - button - kGap, kButtonH}, text.empty() ? ui::tr("editor.goals.no_text") : text,
                Align::Left, text.empty() ? Tone::Dim : Tone::Normal);
        f.button(kMissionTextPage, Rect{m_x + m_w - button, y, button, kButtonH}, ui::tr("editor.goals.text"));
        y += kButtonH + kGap + 2;
    }
    // The goals and loss conditions in two columns (one in the narrow column), on pages.
    constexpr std::int32_t kRow = kButtonH + 4;
    const std::int32_t bottom = foot - kGap;
    const std::int32_t columns = m_w >= 500 ? 2 : 1;
    const std::int32_t column = (m_w - (columns - 1) * 2 * kGap) / columns;
    const std::int32_t label = column * 62 / 100;
    const auto per_column = static_cast<std::size_t>(std::max(1, (bottom - y) / kRow));
    const std::size_t rows_n = mission.goals.size();
    m_page_rows = std::min<std::size_t>(static_cast<std::size_t>(columns) * per_column, 20);
    m_first = rows_n == 0 ? 0 : std::min(m_first, (rows_n - 1) / m_page_rows * m_page_rows);
    const std::size_t rows = (m_page_rows + static_cast<std::size_t>(columns) - 1) / static_cast<std::size_t>(columns);
    for (std::size_t k = 0; k < m_page_rows && m_first + k < rows_n; ++k) {
        const std::int32_t cx = m_x + static_cast<std::int32_t>(k / rows) * (column + 2 * kGap);
        const std::int32_t cy = y + static_cast<std::int32_t>(k % rows) * kRow;
        const EditorRule& r = mission.goals[m_first + k];
        f.label(Rect{cx, cy, label - kGap, kButtonH}, r.label, Align::Left, r.enabled ? Tone::Normal : Tone::Dim);
        f.cycle_button(kFirstRow + static_cast<Id>(k), Rect{cx + label, cy, column - label, kButtonH}, r.value,
                       r.enabled);
    }
    const std::int32_t eighth = (quarter - kGap) / 2;
    if (rows_n > m_page_rows) {
        f.button(kPrevious, Rect{m_x, foot, eighth, kButtonH}, "<", m_first > 0);
        f.button(kNext, Rect{m_x + eighth + kGap, foot, quarter - eighth - kGap, kButtonH}, ">",
                 m_first + m_page_rows < rows_n);
    }
    f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
}

void EditorPanel::layout_scenario(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.scenario.title"), Align::Left, Tone::Heading);
    y += 32;
    constexpr std::int32_t kRow = kButtonH + 4;
    const std::int32_t label = m_w / 2;
    for (std::size_t i = 0; i < model.scenario_rows.size() && i < kEditorScenarioRows; ++i) {
        const EditorRule& r = model.scenario_rows[i];
        f.label(Rect{m_x, y, label - kGap, kButtonH}, r.label, Align::Left, Tone::Normal);
        const Id id = kFirstRow + static_cast<Id>(i);
        if (scenario_row_is_text(static_cast<EditorScenarioRow>(i))) {
            f.button(id, Rect{m_x + label, y, m_w - label, kButtonH}, r.value);
        } else {
            f.cycle_button(id, Rect{m_x + label, y, m_w - label, kButtonH}, r.value, r.enabled);
        }
        offer_tip(Rect{m_x, y, m_w, kButtonH}, r.tip);
        y += kRow;
    }
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    const std::int32_t room = foot - kGap - y - 4;
    if (room >= 2 * 20) {
        f.paragraph(Rect{m_x, y + 4, m_w, std::min(room, 5 * 20)}, ui::tr("editor.scenario.note"), Tone::Dim, 20,
                    ui::tr("editor.scenario.note_short"));
    }
    // The packages, saving to one and closing share the foot, each as wide as its text wants.
    const std::string packages = ui::tr("editor.packages.button", {count(model.packages.size())});
    const std::array<const std::string*, 3> texts = {&packages, &ui::tr("editor.package_save.button"),
                                                     &ui::tr("editor.dialog.close")};
    std::array<double, 3> want{};
    for (std::size_t i = 0; i < texts.size(); ++i) {
        want[i] = std::max(120.0, ui::text_width(m_font, *texts[i]) + 32.0);
    }
    const double all = want[0] + want[1] + want[2];
    const std::int32_t width = m_w - 2 * kGap;
    const auto w0 = static_cast<std::int32_t>(width * want[0] / all);
    const auto w1 = static_cast<std::int32_t>(width * want[1] / all);
    f.button(kPackagesPage, Rect{m_x, foot, w0, kButtonH}, packages);
    offer_tip(Rect{m_x, foot, w0, kButtonH}, ui::tr("editor.packages.button.tip"));
    f.button(kPackageSavePage, Rect{m_x + w0 + kGap, foot, w1, kButtonH}, *texts[1]);
    f.button(kBack, Rect{m_x + w0 + w1 + 2 * kGap, foot, width - w0 - w1, kButtonH}, *texts[2]);
}

void EditorPanel::layout_packages(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.packages.title"), Align::Left, Tone::Heading);
    y += 32;
    f.paragraph(Rect{m_x, y, m_w, 4 * 20}, ui::tr("editor.packages.note"), Tone::Dim, 20);
    y += 4 * 20 + 4;
    if (model.packages.empty()) {
        f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.packages.none"), Align::Left, Tone::Dim);
        y += kLine;
    }
    const std::int32_t label = m_w * 55 / 100;
    for (std::size_t i = 0; i < model.packages.size() && i < kRows; ++i) {
        const EditorRule& r = model.packages[i];
        f.label(Rect{m_x, y, label - kGap, kLine}, r.label, Align::Left, Tone::Normal);
        f.label(Rect{m_x + label, y, m_w - label, kLine}, r.value, Align::Left, r.enabled ? Tone::Dim : Tone::Warning);
        y += kLine;
    }
    const std::int32_t foot = std::max(y + kGap, m_top + m_height - kButtonH - 4);
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    f.button(kScenarioBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.relations.back"));
}

void EditorPanel::layout_package_save(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.package_save.title"), Align::Left, Tone::Heading);
    y += 34;
    const std::size_t n = model.package_folders.size();
    const std::int32_t half = (m_w - kGap) / 2;
    if (n == 0) {
        f.paragraph(Rect{m_x, y, m_w, 4 * 20}, ui::tr("editor.package_save.none"), Tone::Dim, 20);
        y += 4 * 20 + kGap;
        f.button(kScenarioBack, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
        return;
    }
    m_package = std::min(m_package, n - 1);
    const std::string& package = model.package_folders[m_package];
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.package_save.package"));
    y += kLine;
    f.cycle_button(kPackageChoice, Rect{m_x, y, m_w, kButtonH}, ui::from_utf8(package), n > 1);
    y += kButtonH + kGap;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.package_save.name"));
    y += kLine;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    const bool valid = sim::valid_marker_name(m_text);
    const std::string id = package + ":" + m_text;
    const bool taken = valid && std::find(model.package_scenarios.begin(), model.package_scenarios.end(), id) !=
                                    model.package_scenarios.end();
    const std::string note = !valid  ? ui::tr("editor.package_save.bad_name")
                             : taken ? ui::tr("editor.package_save.taken", {ui::from_utf8(id)})
                                     : ui::tr("editor.package_save.where", {ui::from_utf8(package), m_text});
    f.paragraph(Rect{m_x, y, m_w, kNote}, note, valid ? Tone::Dim : Tone::Warning, 20);
    y += kNote + 4;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr(taken ? "editor.save.replace" : "editor.save"), valid);
    f.button(kScenarioBack, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_campaign(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.campaign.title"), Align::Left, Tone::Heading);
    y += 34;
    const std::int32_t quarter = (m_w - 3 * kGap) / 4;
    const std::int32_t foot = m_top + m_height - kButtonH - 4;
    if (model.package_scenario.empty()) {
        f.paragraph(Rect{m_x, y, m_w, 4 * 20}, ui::tr("editor.campaign.no_package"), Tone::Dim, 20);
        f.button(kBack, Rect{m_x + m_w - quarter, foot, quarter, kButtonH}, ui::tr("editor.dialog.close"));
        return;
    }
    const std::size_t n = model.campaigns.size();
    for (std::size_t c = 0; c < n && !m_campaign_pick.empty(); ++c) {
        if (model.campaigns[c].name == m_campaign_pick) {
            m_campaign = c;
            m_campaign_pick.clear();
        }
    }
    m_campaign = std::min(m_campaign, n);
    m_new_campaign = m_campaign == n;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.campaign.campaign"));
    y += kLine;
    f.cycle_button(kCampaignChoice, Rect{m_x, y, m_w, kButtonH},
                   m_new_campaign ? ui::tr("editor.campaign.new") : ui::from_utf8(model.campaigns[m_campaign].name),
                   n > 0);
    y += kButtonH + kGap;
    const bool taken = std::any_of(model.campaigns.begin(), model.campaigns.end(),
                                   [&](const EditorModel::Campaign& c) { return c.name == m_text; });
    if (m_new_campaign) {
        f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.campaign.name"));
        y += kLine;
        f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
        y += 38;
    }
    static const std::vector<std::string> kNone;
    const std::vector<std::string>& parts = m_new_campaign ? kNone : model.campaigns[m_campaign].parts;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.campaign.parts"), Align::Left, Tone::Dim);
    y += kLine;
    if (parts.empty()) {
        f.label(Rect{m_x + 8, y, m_w - 8, kLine}, ui::tr("editor.campaign.no_parts"), Align::Left, Tone::Dim);
        y += kLine;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::string& id = parts[i];
        const bool own = id == model.package_scenario;
        const std::string name = ui::from_utf8(id.substr(id.find(':') + 1));
        f.label(Rect{m_x + 8, y, m_w - 8, kLine},
                ui::tr(own ? "editor.campaign.part_this" : "editor.campaign.part", {count(i + 1), name}), Align::Left,
                own ? Tone::Normal : Tone::Dim);
        y += kLine;
    }
    if (!m_new_campaign) {
        // How the parts open: one after the other (as the original's campaigns), or all at once.
        y += 4;
        const std::int32_t label = m_w * 45 / 100;
        f.label(Rect{m_x, y, label - kGap, kButtonH}, ui::tr("editor.campaign.order"));
        f.cycle_button(kCampaignOrder, Rect{m_x + label, y, m_w - label, kButtonH},
                       ui::tr(model.campaigns[m_campaign].parts_free ? "editor.campaign.order_all"
                                                                     : "editor.campaign.order_turn"));
        y += kButtonH;
    }
    const auto at = std::find(parts.begin(), parts.end(), model.package_scenario);
    const bool contained = at != parts.end();
    const bool full = parts.size() >= assets::kMaxCampaignParts;
    const bool named = !m_new_campaign || (sim::valid_marker_name(m_text) && !taken);
    const std::string note = contained ? ui::tr("editor.campaign.contained")
                             : full    ? ui::tr("editor.campaign.full")
                             : !named  ? ui::tr(taken ? "editor.campaign.taken" : "editor.package_save.bad_name")
                                       : ui::tr("editor.campaign.note");
    y += 4;
    f.paragraph(Rect{m_x, y, m_w, std::max(2 * 20, foot - kGap - y)}, note,
                !named && !m_text.empty() ? Tone::Warning : Tone::Dim, 20);
    // The buttons as wide as their labels need: adding most, closing least.
    const std::int32_t room = m_w - 2 * kGap;
    const std::int32_t add_w = room * 45 / 100;
    const std::int32_t remove_w = room * 30 / 100;
    f.button(kCampaignAdd, Rect{m_x, foot, add_w, kButtonH}, ui::tr("editor.campaign.add", {count(parts.size() + 1)}),
             !contained && !full && named);
    f.button(kCampaignRemove, Rect{m_x + add_w + kGap, foot, remove_w, kButtonH}, ui::tr("editor.campaign.remove"),
             contained && at + 1 == parts.end() && parts.size() > 1);
    f.button(kBack, Rect{m_x + add_w + remove_w + 2 * kGap, foot, room - add_w - remove_w, kButtonH},
             ui::tr("editor.dialog.close"));
}

void EditorPanel::layout_goal_text(const EditorModel& model) {
    const bool scenario = m_page == Page::ScenarioText;
    if (!scenario && m_mission >= model.missions.size()) {
        m_page = Page::Goals;
        layout_goals(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    const std::string title = scenario && m_scenario_row < model.scenario_rows.size()
                                  ? model.scenario_rows[m_scenario_row].label
                                  : ui::tr("editor.goals.text_title", {count(m_mission + 1)});
    f.label(Rect{m_x, y, m_w, 28}, title, Align::Left, Tone::Heading);
    y += 34;
    // The field is one line: a line break shows as a space there, the text below shows it.
    std::string line = m_text;
    std::replace(line.begin(), line.end(), '\n', ' ');
    f.field(kField, Rect{m_x, y, m_w, 32}, line);
    y += 38;
    // The whole text as it will read, the field showing its end only.
    const std::int32_t room = std::max(2 * 20, m_top + m_height - 4 - kButtonH - kGap - y);
    f.paragraph(Rect{m_x, y, m_w, room},
                m_text.empty() ? ui::tr(scenario ? "editor.scenario.text_note" : "editor.goals.text_note") : m_text,
                m_text.empty() ? Tone::Dim : Tone::Normal, 20);
    y += room + kGap;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename_ok"));
    f.button(kGoalsBack, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

std::optional<EditorRequest> EditorPanel::press_scenario(Id id, const EditorModel& model, bool forward, bool& known) {
    switch (id) {
        case kRulesPage:
            m_page = Page::Rules;
            m_first = 0;
            return std::nullopt;
        case kGoalsPage:
            m_page = Page::Goals;
            m_first = 0;
            return std::nullopt;
        case kMissionAdd:
            if (model.missions.size() >= model.max_missions) {
                return std::nullopt;
            }
            m_mission = model.missions.size();  // the new one shows
            m_first = 0;
            return EditorRequest{EditorRequest::Kind::MissionAdd};
        case kMissionRemove:
            if (m_mission >= model.missions.size()) {
                return std::nullopt;
            }
            return EditorRequest{EditorRequest::Kind::MissionRemove, m_mission};
        case kMissionTextPage:
            if (m_mission < model.missions.size()) {
                m_page = Page::GoalText;
                m_text = model.missions[m_mission].text;
                m_form.set_focus(kField);
            }
            return std::nullopt;
        case kGoalsBack:
            m_page = m_page == Page::ScenarioText ? Page::Scenario : Page::Goals;
            m_form.set_focus(std::nullopt);
            return std::nullopt;
        case kScenarioPage:
            m_page = Page::Scenario;
            return std::nullopt;
        case kRandomPage:
            if (model.has_plan) {
                m_page = Page::Random;
                m_first = 0;
            }
            return std::nullopt;
        case kRandomRoll:
            return EditorRequest{EditorRequest::Kind::RandomRoll};
        case kPreviewEnd:
            return EditorRequest{EditorRequest::Kind::RandomPreviewEnd};
        case kRandomBack:
            m_page = Page::Rules;
            m_first = 0;
            return std::nullopt;
        case kRulesOwn:
            return EditorRequest{EditorRequest::Kind::RulesPreset, model.rules_own ? 0U : 3U};
        case kRulesOriginal:
            return EditorRequest{EditorRequest::Kind::RulesPreset, 1};
        case kRulesOpen1602:
            return EditorRequest{EditorRequest::Kind::RulesPreset, 2};
        case kPackagesPage:
            m_page = Page::Packages;
            return std::nullopt;
        case kPackageSavePage:
            m_page = Page::PackageSave;
            m_package = model.package_folder;
            m_text = model.package_name;
            m_form.set_focus(kField);
            m_form.select_all();
            return std::nullopt;
        case kPackageChoice:
            if (!model.package_folders.empty()) {
                m_package =
                    step(std::min(m_package, model.package_folders.size() - 1), model.package_folders.size(), forward);
            }
            return std::nullopt;
        case kCampaignChoice:
            m_campaign = step(std::min(m_campaign, model.campaigns.size()), model.campaigns.size() + 1, forward);
            m_new_campaign = m_campaign == model.campaigns.size();
            m_text.clear();
            m_form.set_focus(m_new_campaign ? std::optional<Id>(kField) : std::nullopt);
            return std::nullopt;
        case kCampaignAdd:
            if (m_new_campaign || m_campaign >= model.campaigns.size()) {
                return commit_name();
            } else {
                EditorRequest r{EditorRequest::Kind::CampaignAdd};
                r.name = model.campaigns[m_campaign].name;
                return r;
            }
        case kCampaignOrder:
            if (!m_new_campaign && m_campaign < model.campaigns.size()) {
                EditorRequest r{EditorRequest::Kind::CampaignOrder};
                r.name = model.campaigns[m_campaign].name;
                r.index = model.campaigns[m_campaign].parts_free ? 0 : 1;
                return r;
            }
            return std::nullopt;
        case kCampaignRemove:
            if (m_campaign < model.campaigns.size()) {
                EditorRequest r{EditorRequest::Kind::CampaignRemove};
                r.name = model.campaigns[m_campaign].name;
                return r;
            }
            return std::nullopt;
        case kScenarioBack:
            m_page = Page::Scenario;
            m_form.set_focus(std::nullopt);
            return std::nullopt;
        case kMarkerRename:
            if (model.marker && *model.marker < model.markers.size()) {
                m_marker = *model.marker;
                m_text = model.markers[m_marker].name;
                m_page = Page::MarkerName;
                m_form.set_focus(kField);
                m_form.select_all();
            }
            return std::nullopt;
        case kMarkerRemove:
            if (model.marker && *model.marker < model.markers.size()) {
                return EditorRequest{EditorRequest::Kind::MarkerRemove, *model.marker};
            }
            return std::nullopt;
        case kMarkerShipStart:
            if (model.marker && *model.marker < model.markers.size()) {
                return EditorRequest{EditorRequest::Kind::MarkerShipStart, *model.marker};
            }
            return std::nullopt;
        case kMarkerBack:
            m_page = Page::Markers;
            m_form.set_focus(std::nullopt);
            return std::nullopt;
        case kScriptLoad:
            m_page = Page::ScriptFiles;
            m_first = 0;
            return EditorRequest{EditorRequest::Kind::ListScripts};
        case kScriptReload:
            return EditorRequest{EditorRequest::Kind::ScriptReload};
        case kScriptRemove:
            return EditorRequest{EditorRequest::Kind::ScriptRemove};
        case kScriptBack:
            m_page = Page::Script;
            return std::nullopt;
        default:
            break;
    }
    if (id >= kFirstRow && id < kFirstRow + 20 && m_page == Page::Rules) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (index < model.rules.size() && model.rules_own) {
            EditorRequest r{EditorRequest::Kind::RuleStep, index};
            r.amount = forward ? 1U : 0U;
            return r;
        }
        return std::nullopt;
    }
    if (id >= kMissionTab && id < kMissionTab + static_cast<Id>(kMissionTabs)) {
        m_mission = static_cast<std::size_t>(id - kMissionTab);
        m_first = 0;
        return std::nullopt;
    }
    if (id >= kMissionHolder && id < kMissionHolder + static_cast<Id>(sim::kMaxPlayers) &&
        m_mission < model.missions.size()) {
        EditorRequest r{EditorRequest::Kind::MissionHolder, m_mission};
        r.amount = static_cast<std::uint32_t>(id - kMissionHolder);
        return r;
    }
    if (id >= kFirstRow && id < kFirstRow + static_cast<Id>(kEditorScenarioRows) && m_page == Page::Scenario) {
        const auto row = static_cast<std::size_t>(id - kFirstRow);
        if (scenario_row_is_text(static_cast<EditorScenarioRow>(row))) {
            m_page = Page::ScenarioText;
            m_scenario_row = row;
            m_text = row < model.scenario_texts.size() ? model.scenario_texts[row] : std::string();
            m_form.set_focus(kField);
            return std::nullopt;
        }
        EditorRequest r{EditorRequest::Kind::ScenarioStep, row};
        r.amount = forward ? 1U : 0U;
        return r;
    }
    if (id >= kFirstRow && id < kFirstRow + 20 && m_page == Page::Goals) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (m_mission < model.missions.size() && index < model.missions[m_mission].goals.size()) {
            EditorRequest r{EditorRequest::Kind::GoalStep, m_mission};
            r.goal = index;
            r.amount = forward ? 1U : 0U;
            return r;
        }
        return std::nullopt;
    }
    if (id >= kFirstRow && id < kFirstRow + 20 && m_page == Page::Random) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (index < model.randoms.size()) {
            EditorRequest r{EditorRequest::Kind::RandomStep, index};
            r.amount = forward ? 1U : 0U;
            return r;
        }
        return std::nullopt;
    }
    if (id >= kFirstRow && id < kFirstRow + static_cast<Id>(kRows) && m_page == Page::Markers) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (index < model.markers.size()) {
            return EditorRequest{EditorRequest::Kind::MarkerSelect, index};
        }
        return std::nullopt;
    }
    known = false;
    return std::nullopt;
}

}  // namespace o1602::app
