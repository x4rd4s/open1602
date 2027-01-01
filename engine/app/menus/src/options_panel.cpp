// SPDX-License-Identifier: GPL-3.0-or-later
#include "options_panel.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "o1602/ui/form.hpp"
#include "o1602/ui/list_scroll.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

namespace o1602::app {

namespace {

// OPTION.GAD
constexpr std::int32_t kOptionTitle = 47002;
constexpr std::int32_t kPageDisk = 47011;
constexpr std::int32_t kPageMusik = 47012;
constexpr std::int32_t kPageAnno = 47013;
constexpr std::int32_t kMonitor = 47014;
constexpr std::int32_t kMission = 47015;
constexpr std::int32_t kHistoryGameOptions = 47016;  ///< the History Edition's own settings screen
/// The original's three resolutions; Open1602: window, full screen and the window "Einstellungen".
constexpr std::int32_t kResolution = 47021;  ///< + 0..2
constexpr std::int32_t kResolutionLabel = 47031;
constexpr std::int32_t kWindowRow = kResolution;
constexpr std::int32_t kFullscreenRow = kResolution + 1;
constexpr std::int32_t kDisplayRow = kResolution + 2;
// DISK.GAD
constexpr std::int32_t kDiskTitle = 48002;
constexpr std::int32_t kSave = 48011;
constexpr std::int32_t kLoad = 48012;
constexpr std::int32_t kQuit = 48013;
constexpr std::int32_t kSlotName = 48021;    ///< + slot
constexpr std::int32_t kSlotHumans = 48041;  ///< + slot
constexpr std::int32_t kSlotFrame = 48061;   ///< + slot
constexpr std::size_t kSlotRows = 12;        ///< rows of the layout at most (the History Edition's: 10)
/// Open1602: the savegames scroll; the last row gives its place to the arrows of MUSIK.GAD (the
/// History Edition has arrows of its own below the list).
constexpr std::int32_t kSlotsDown = 48081;  ///< added to DISK.GAD
constexpr std::int32_t kSlotsUp = 48082;
// The History Edition's DISK.GAD: a button for a new savegame and arrows of its own below the list.
constexpr std::int32_t kHistoryNewSave = 48014;
constexpr std::int32_t kHistorySlotsDown = 48016;
constexpr std::int32_t kHistorySlotsUp = 48017;
// Buttons the History Edition added that Open1602 has no use for yet: they are left out. Taken
// out of this list, a button shows again (and then needs something to do in mouse()).
constexpr std::array<std::int32_t, 2> kUnusedHistoryButtons{kHistoryGameOptions, kHistoryNewSave};
// MUSIK.GAD
constexpr std::int32_t kMusikTitle = 49002;
constexpr std::int32_t kListDown = 49011;
constexpr std::int32_t kListUp = 49012;
constexpr std::int32_t kMusicLess = 49013;
constexpr std::int32_t kMusicMore = 49014;
constexpr std::int32_t kMusicSlider = 49015;
constexpr std::int32_t kEffectsLess = 49016;
constexpr std::int32_t kEffectsMore = 49017;
constexpr std::int32_t kEffectsSlider = 49018;
constexpr std::int32_t kSequential = 49021;
constexpr std::int32_t kRandom = 49022;
constexpr std::int32_t kTest = 49023;
constexpr std::int32_t kMusicSwitch = 49024;
constexpr std::int32_t kMusicLabel = 49025;
constexpr std::int32_t kEffectsSwitch = 49026;
constexpr std::int32_t kEffectsLabel = 49027;
constexpr std::int32_t kTrackBox = 49031;    ///< + row
constexpr std::int32_t kTrackTitle = 49041;  ///< + row
constexpr std::int32_t kTrackFrame = 49051;  ///< + row
constexpr std::size_t kTrackRows = 6;
// ANNO.GAD
constexpr std::int32_t kSpeechBack = 66001;  ///< the box behind the voice rows (12 rows tall)
constexpr std::int32_t kSpeechHeading = 66002;
constexpr std::int32_t kSpeechTitle = 66003;
constexpr std::int32_t kSpeechSwitch = 66004;
constexpr std::int32_t kVideoBack = 66005;  ///< the video part's picture, from the voice box's edge
constexpr std::int32_t kVideoHeading = 66006;
constexpr std::int32_t kVideoTitle = 66007;
constexpr std::int32_t kVideoSwitch = 66008;
constexpr std::int32_t kSpeechBox = 66021;      ///< + row
constexpr std::int32_t kSpeechLabel = 66031;    ///< + row
constexpr std::size_t kOriginalSpeechRows = 7;  ///< [SPEECHKIND]
/// Open1602 adds a row for the trade routes (audio::kSpeechRoutes) below the original's seven.
constexpr std::size_t kSpeechRows = audio::kMessageKinds - 1;
static_assert(audio::kSpeechRoutes == kSpeechRows, "the trade routes are the last row");
/// Open1602: a kind opens in place and shows its messages one by one (audio::kSpeechLines); the
/// list scrolls with the arrows of MUSIK.GAD beside the two switches at the foot of the page.
constexpr std::int32_t kSpeechOpen = 66101;  ///< + row: its name, and the mark behind a kind that opens
constexpr std::int32_t kSpeechHalf = 66111;  ///< + row: the lamp's left half, some lines are off
constexpr std::int32_t kSpeechDown = 66121;
constexpr std::int32_t kSpeechUp = 66122;
constexpr std::int32_t kSpeechArrowsY = 718;
constexpr std::int32_t kSpeechIndent = 18;    ///< the lines stand right of their kind
constexpr std::int32_t kSpeechEdge = 5;       ///< a name ends before the frame
constexpr std::int32_t kSpeechMarkRoom = 24;  ///< for the mark at a row's right end
constexpr std::int32_t kLampHalf = 9;         ///< columns of the lamp's 17
constexpr std::int32_t kSpeechPitch = 25;     ///< ANNO.GAD's rows
/// The page has room for an eighth row only in the stone around the two headings: the voice
/// heading moves up 4, the voice box 12 (it is a picture of twelve rows,
/// of which seven show in the original; moved up a row more it shows eight), the video heading 7
/// down. The video part's picture starts with the voice box's bottom edge, then stone, the video
/// heading and the video box; it is drawn in three pieces with the stone between them left out.
constexpr std::int32_t kSpeechHeadingUp = 4;
constexpr std::int32_t kSpeechBoxUp = 12;
constexpr std::int32_t kVideoHeadingDown = 7;
struct PictureBand {
    std::int32_t id;     ///< kVideoBack, or a piece added after it
    std::int32_t first;  ///< rows of the picture
    std::int32_t count;
    std::int32_t dy;  ///< moved down
};
constexpr std::array<PictureBand, 3> kVideoBackBands{{
    {kVideoBack, 52, 77, 0},                     // the video box as in the original
    {66091, 0, 4, kSpeechPitch - kSpeechBoxUp},  // the voice box's bottom edge
    {66092, 10, 35, kVideoHeadingDown},          // under the video heading
}};
constexpr std::int32_t kVideoBox = 66041;  ///< kinds {1, 2}, 5, 7
constexpr std::int32_t kVideoLabel = 66051;

constexpr std::int32_t kMinVolume = audio::kMinVolume;  ///< 1/100 dB
constexpr std::int32_t kVolumeStep = 50;

/// Adds the list arrows of MUSIK.GAD (their pictures, sizes and columns) at height `y`.
void add_list_arrows(assets::GadgetLayout& layout, const assets::GadgetLayout& musik, std::int32_t down_id,
                     std::int32_t up_id, std::int32_t y) {
    const assets::Gadget* down = musik.find(kListDown);
    if (down == nullptr) {
        return;
    }
    for (const auto& [from, to] : {std::pair{kListDown, down_id}, std::pair{kListUp, up_id}}) {
        const assets::Gadget* g = musik.find(from);
        if (g == nullptr) {
            continue;
        }
        assets::Gadget arrow = *g;
        arrow.id = to;
        arrow.base = static_cast<std::int32_t>(layout.gadgets.size());
        arrow.pos[1] = y + (g->pos[1] - down->pos[1]);
        layout.gadgets.push_back(arrow);
    }
}

/// DISK.GAD with the list arrows in the place of the last savegame row.
assets::GadgetLayout with_slot_arrows(assets::GadgetLayout disk, const assets::GadgetLayout& musik) {
    if (disk.find(kHistorySlotsDown) != nullptr && disk.find(kHistorySlotsUp) != nullptr) {
        return disk;  // the History Edition's own
    }
    const assets::Gadget* last_row = disk.find(kSlotName + static_cast<std::int32_t>(kSlotRows - 1));
    if (last_row != nullptr) {
        add_list_arrows(disk, musik, kSlotsDown, kSlotsUp, last_row->pos[1]);
    }
    return disk;
}

/// ANNO.GAD with an eighth voice row, the trade routes: the same box and label as the seven above
/// it, the page's pictures unchanged but moved closer together (kSpeechHeadingUp ...).
assets::GadgetLayout with_routes_row(assets::GadgetLayout anno) {
    const auto last = static_cast<std::int32_t>(kOriginalSpeechRows - 1);
    const auto back = anno.index_of(kVideoBack);
    const assets::Gadget* box = anno.find(kSpeechBox + last);
    const assets::Gadget* label = anno.find(kSpeechLabel + last);
    if (!back || anno.find(kSpeechBack) == nullptr || box == nullptr || label == nullptr) {
        return anno;
    }
    std::vector<assets::Gadget> rows;
    for (const assets::Gadget* g : {box, label}) {
        assets::Gadget row = *g;
        row.id += 1;
        row.pos[1] += kSpeechPitch - kSpeechBoxUp;
        rows.push_back(row);
    }
    const auto move = [&anno](std::int32_t id, std::int32_t dy) {
        for (assets::Gadget& g : anno.gadgets) {
            if (g.id == id) {
                g.pos[1] += dy;
            }
        }
    };
    move(kSpeechHeading, -kSpeechHeadingUp);
    move(kSpeechTitle, -kSpeechHeadingUp);
    move(kSpeechBack, -kSpeechBoxUp);
    for (std::int32_t k = 0; k <= last; ++k) {
        move(kSpeechBox + k, -kSpeechBoxUp);
        move(kSpeechLabel + k, -kSpeechBoxUp);
    }
    move(kVideoHeading, kVideoHeadingDown);
    move(kVideoTitle, kVideoHeadingDown);
    // The pieces of the video part's picture follow it; the indices behind them grow.
    const auto after = static_cast<std::int32_t>(*back + 1);
    const auto added = static_cast<std::int32_t>(kVideoBackBands.size() - 1);
    for (assets::Gadget& g : anno.gadgets) {
        if (g.base >= after) {
            g.base += added;
        }
    }
    std::vector<assets::Gadget> pieces;
    for (std::size_t i = 1; i < kVideoBackBands.size(); ++i) {
        assets::Gadget piece = anno.gadgets[*back];
        piece.id = kVideoBackBands[i].id;
        piece.pos[1] += kVideoBackBands[i].dy;
        pieces.push_back(piece);
    }
    anno.gadgets.insert(anno.gadgets.begin() + after, pieces.begin(), pieces.end());
    for (assets::Gadget& row : rows) {
        if (row.base >= after) {
            row.base += added;
        }
    }
    anno.gadgets.insert(anno.gadgets.end(), rows.begin(), rows.end());
    return anno;
}

/// The voice list's own gadgets on top of with_routes_row(): per row the name that opens a kind and
/// the lamp's half, and the arrows.
assets::GadgetLayout with_speech_list(assets::GadgetLayout anno, const assets::GadgetLayout& musik) {
    for (std::int32_t r = 0; r < static_cast<std::int32_t>(kSpeechRows); ++r) {
        const assets::Gadget* box = anno.find(kSpeechBox + r);
        const assets::Gadget* label = anno.find(kSpeechLabel + r);
        if (box == nullptr || label == nullptr) {
            continue;
        }
        assets::Gadget half = *box;
        half.id = kSpeechHalf + r;
        half.no_select = true;
        half.gfx = box->gfx + box->press_offset;
        half.press_offset = 0;
        assets::Gadget open = half;
        open.id = kSpeechOpen + r;
        open.no_select = false;
        open.toggle = false;
        open.pos = {box->pos[0] + box->size[0], box->pos[1]};
        open.size = {std::max(label->size[0] - box->size[0], 0), box->size[1]};
        open.offset = {static_cast<std::int16_t>(open.size[0] - kSpeechMarkRoom + 4), 5};
        for (assets::Gadget* g : {&half, &open}) {
            g->base = static_cast<std::int32_t>(anno.gadgets.size());
            anno.gadgets.push_back(*g);
        }
    }
    add_list_arrows(anno, musik, kSpeechDown, kSpeechUp, kSpeechArrowsY);
    return anno;
}

bool track_enabled(const audio::AudioSettings& a, const std::string& title) {
    return std::find(a.disabled_songs.begin(), a.disabled_songs.end(), title) == a.disabled_songs.end();
}

void set_track_enabled(audio::AudioSettings& a, const std::string& title, bool on) {
    std::erase(a.disabled_songs, title);
    if (!on) {
        a.disabled_songs.push_back(title);
    }
}

}  // namespace

OptionsPanel::OptionsPanel(assets::GadgetLayout option, assets::GadgetLayout disk, assets::GadgetLayout musik,
                           assets::GadgetLayout anno, const assets::TextTable* texts)
    : m_option(std::move(option), 1.0),
      m_disk(with_slot_arrows(std::move(disk), musik), 1.0),
      m_anno(with_speech_list(with_routes_row(std::move(anno)), musik), 1.0),
      m_musik(std::move(musik), 1.0),
      m_texts(texts) {
    m_option.set_text(kOptionTitle, text("GAME", 25));
    m_disk.set_text(kDiskTitle, text("GAME", 26));
    m_musik.set_text(kMusikTitle, text("GAME", 27));
    m_musik.set_text(kMusicLabel, text("GAME", 30));
    m_musik.set_text(kEffectsLabel, text("GAME", 31));
    m_anno.set_text(kSpeechTitle, text("GAME", 28));
    m_anno.set_text(kVideoTitle, text("GAME", 29));
    for (std::int32_t r = 0; r < static_cast<std::int32_t>(kSpeechRows); ++r) {
        m_anno.set_columns(kSpeechHalf + r, 0, kLampHalf);
    }
    for (std::size_t k = 0; k < 3; ++k) {
        m_anno.set_text(kVideoLabel + static_cast<std::int32_t>(k), text("VIDEOKIND", k));
    }
    if (m_anno.layout().find(kVideoBackBands[1].id) != nullptr) {
        for (const PictureBand& b : kVideoBackBands) {
            m_anno.set_rows(b.id, b.first, b.count);
        }
    }
    const assets::GadgetLayout& l = m_disk.layout();
    if (const auto g = l.index_of(kSlotHumans)) {
        m_humans_icon = l.gadgets[*g].gfx;
    }
    while (m_slot_rows < kSlotRows && l.find(kSlotName + static_cast<std::int32_t>(m_slot_rows)) != nullptr) {
        ++m_slot_rows;
    }
    if (l.find(kHistorySlotsDown) != nullptr && l.find(kHistorySlotsUp) != nullptr) {
        m_slots_down = kHistorySlotsDown;
        m_slots_up = kHistorySlotsUp;
        m_slot_rows_shown = m_slot_rows;
    } else {
        m_slots_down = kSlotsDown;
        m_slots_up = kSlotsUp;
        m_slot_rows_shown = m_slot_rows > 0 ? m_slot_rows - 1 : 0;
    }
    for (const std::int32_t id : kUnusedHistoryButtons) {
        m_option.set_visible(id, false);
        m_disk.set_visible(id, false);
    }
}

std::string OptionsPanel::text(std::string_view section, std::size_t line) const {
    if (m_texts == nullptr) {
        return {};
    }
    const auto& lines = m_texts->section(std::string(section));
    return line < lines.size() ? lines[line] : std::string();
}

void OptionsPanel::set_scale(double scale) {
    for (ui::Panel* p : {&m_option, &m_disk, &m_musik, &m_anno}) {
        p->set_scale(scale);
    }
}

ui::Panel& OptionsPanel::panel() {
    switch (m_page) {
        case Page::Disk:
            return m_disk;
        case Page::Musik:
            return m_musik;
        case Page::Anno:
            return m_anno;
        case Page::Root:
            break;
    }
    return m_option;
}

void OptionsPanel::opened() noexcept {
    m_page = Page::Root;
    m_then_quit = false;
    m_tapped = false;
    stop_editing();
    m_renamed = false;
    m_speech_open = 0;
    m_speech_first = 0;
}

bool OptionsPanel::back() {
    if (m_page == Page::Root) {
        return false;
    }
    stop_editing();
    m_renamed = false;
    m_then_quit = false;
    m_tapped = false;
    m_page = Page::Root;
    return true;
}

void OptionsPanel::stop_editing() {
    m_editing = false;
}

void OptionsPanel::refresh(const OptionsModel& model) {
    switch (m_page) {
        case Page::Root:
            // The original offers no resolutions in a game of several players; window and
            // full screen concern this computer alone, so Open1602 offers them always. The texts are
            // set here: the language may change after the panel was made.
            m_option.set_text(kResolutionLabel, ui::tr("options.window"));
            m_option.set_text(kResolutionLabel + 1, ui::tr("options.fullscreen"));
            m_option.set_text(kResolutionLabel + 2, ui::tr("options.display"));
            m_option.set_selected(kWindowRow, !model.fullscreen);
            m_option.set_selected(kFullscreenRow, model.fullscreen);
            m_option.set_selected(kDisplayRow, false);
            m_option.set_selected(kMission, model.mission_window);
            break;
        case Page::Disk:
            refresh_disk(model);
            break;
        case Page::Musik:
            refresh_musik(model);
            break;
        case Page::Anno:
            refresh_anno(model);
            break;
    }
}

void OptionsPanel::refresh_disk(const OptionsModel& model) {
    const std::size_t count = model.slot_names.size();
    m_slot_first = std::min(m_slot_first, count > m_slot_rows_shown ? count - m_slot_rows_shown : 0);
    for (std::size_t r = 0; r < m_slot_rows; ++r) {
        const auto k = static_cast<std::int32_t>(r);
        const std::size_t i = m_slot_first + r;
        const bool shown = r < m_slot_rows_shown && i < count;
        m_disk.set_visible(kSlotName + k, shown);
        m_disk.set_visible(kSlotFrame + k, shown);
        if (!shown) {
            m_disk.set_visible(kSlotHumans + k, false);
            continue;
        }
        // The name being typed shows with the cursor; it is kept only when saved (U-037).
        const bool typing = m_editing && i == m_slot;
        const bool renamed = m_renamed && i == m_slot;
        const std::uint8_t humans = i < model.slot_humans.size() ? model.slot_humans[i] : 0;
        // The icons show two to four humans; more are counted after the name (LC-6).
        std::string name = renamed ? m_name : model.slot_names[i];
        if (humans > 4 && !typing) {
            name = ui::tr("options.slot.humans", {name, std::to_string(humans)});
        }
        if (name.empty()) {
            name = ui::tr("options.slot.empty");  // a free slot shows as one, not as a blank row
        }
        m_disk.set_text(kSlotName + k, typing ? m_name : name);
        std::optional<ui::TextMark> mark;
        if (typing) {
            const auto [first, last] = m_caret.selection(m_name);
            mark = ui::TextMark{m_caret.caret(m_name), first, last};
        }
        m_disk.set_mark(kSlotName + k, mark);
        // A long name ends in "..." instead of running past the row, or under the icon of the
        // humans; the one being typed is whole.
        std::optional<std::int32_t> room;
        const auto name_at = m_disk.position(kSlotName + k);
        const auto icon_at = m_disk.position(kSlotHumans + k);
        if (humans >= 2 && name_at && icon_at && (*icon_at)[0] > (*name_at)[0]) {
            room = (*icon_at)[0] - (*name_at)[0];
        }
        m_disk.set_fit(kSlotName + k, !typing, room);
        m_disk.set_visible(kSlotHumans + k, humans >= 2);
        if (humans >= 2) {
            m_disk.set_graphic(kSlotHumans + k, m_humans_icon - 1 + std::min<std::int32_t>(humans, 4), 0);
        }
        m_disk.set_selected(kSlotFrame + k, i == m_slot);
        m_disk.set_hidden(kSlotFrame + k, i != m_slot);
    }
    const bool scrolls = count > m_slot_rows_shown;
    m_disk.set_visible(m_slots_up, scrolls);
    m_disk.set_visible(m_slots_down, scrolls);
    m_disk.set_inactive(m_slots_up, m_slot_first == 0);
    m_disk.set_inactive(m_slots_down, m_slot_first + m_slot_rows_shown >= count);
    m_disk.set_inactive(kSave, m_slot < model.reserved_slots);
    // A client of a game of several players cannot load.
    m_disk.set_visible(kLoad, !model.multiplayer);
}

void OptionsPanel::refresh_musik(const OptionsModel& model) {
    const audio::AudioSettings& a = model.audio;
    const std::size_t count = model.tracks.size();
    m_list_first = std::min(m_list_first, count > kTrackRows ? count - kTrackRows : 0);
    for (std::size_t r = 0; r < kTrackRows; ++r) {
        const auto k = static_cast<std::int32_t>(r);
        const std::size_t t = m_list_first + r;
        const bool shown = t < count;
        m_musik.set_visible(kTrackBox + k, shown);
        m_musik.set_visible(kTrackTitle + k, shown);
        m_musik.set_visible(kTrackFrame + k, shown);
        if (!shown) {
            continue;
        }
        m_musik.set_text(kTrackTitle + k, model.tracks[t]);
        m_musik.set_selected(kTrackBox + k, track_enabled(a, model.tracks[t]));
        m_musik.set_hidden(kTrackFrame + k, model.tracks[t] != model.playing);
    }
    // The original hides the up arrow at the top but only greys the down arrow at the bottom (M7);
    // Open1602 greys both.
    m_musik.set_disabled(kListUp, m_list_first == 0);
    m_musik.set_disabled(kListDown, m_list_first + kTrackRows >= count);
    if (m_musik.held() != kMusicSlider) {
        m_musik.set_slider(kMusicSlider, 0, a.music_volume - kMinVolume, -kMinVolume);
    }
    if (m_musik.held() != kEffectsSlider) {
        m_musik.set_slider(kEffectsSlider, 0, a.effect_volume - kMinVolume, -kMinVolume);
    }
    m_musik.set_selected(kSequential, !a.random_music);
    m_musik.set_selected(kRandom, a.random_music);
    m_musik.set_selected(kMusicSwitch, !a.music);  // crossed out: off
    m_musik.set_selected(kEffectsSwitch, !a.effects);
}

std::vector<OptionsPanel::SpeechRow> OptionsPanel::speech_rows() const {
    std::vector<SpeechRow> rows;
    for (std::uint8_t kind = 1; kind < audio::kMessageKinds; ++kind) {
        rows.push_back({kind, std::nullopt});
        for (std::size_t i = 0; kind == m_speech_open && i < audio::kSpeechLines.size(); ++i) {
            if (audio::kSpeechLines[i].kind == kind) {
                rows.push_back({kind, i});
            }
        }
    }
    return rows;
}

bool OptionsPanel::opens(const SpeechRow& row) {
    return !row.line &&
           std::ranges::any_of(audio::kSpeechLines, [&row](const audio::SpeechLine& l) { return l.kind == row.kind; });
}

std::optional<OptionsPanel::SpeechRow> OptionsPanel::speech_row(std::int32_t id, std::int32_t first) const {
    if (id < first || id >= first + static_cast<std::int32_t>(kSpeechRows)) {
        return std::nullopt;
    }
    const std::vector<SpeechRow> rows = speech_rows();
    const std::size_t i = m_speech_first + static_cast<std::size_t>(id - first);
    return i < rows.size() ? std::optional(rows[i]) : std::nullopt;
}

void OptionsPanel::open_kind(std::uint8_t kind) {
    m_speech_open = m_speech_open == kind ? 0 : kind;
    const std::vector<SpeechRow> rows = speech_rows();
    const std::size_t at = kind - 1U;  // the kinds before it are closed
    const auto lines =
        static_cast<std::size_t>(std::ranges::count_if(rows, [](const SpeechRow& r) { return r.line.has_value(); }));
    // The kind itself stays in view, its last line too if there is room for both.
    const std::size_t end = std::min(at + 1 + lines, at + kSpeechRows);
    m_speech_first = std::clamp(m_speech_first, end > kSpeechRows ? end - kSpeechRows : 0, at);
    m_speech_first = ui::wheel_scroll(m_speech_first, rows.size(), kSpeechRows, 0);
}

void OptionsPanel::refresh_anno(const OptionsModel& model) {
    const audio::AudioSettings& a = model.audio;
    m_anno.set_selected(kSpeechSwitch, !a.speech[0]);  // crossed out: all off
    const std::vector<SpeechRow> rows = speech_rows();
    for (std::size_t r = 0; r < kSpeechRows; ++r) {  // the list is never shorter
        const SpeechRow& row = rows[m_speech_first + r];
        const auto k = static_cast<std::int32_t>(r);
        const audio::SpeechState state = !row.line                      ? audio::speech_state(a, row.kind)
                                         : audio::line_on(a, *row.line) ? audio::SpeechState::On
                                                                        : audio::SpeechState::Off;
        const bool opening = opens(row);
        // The texts are set here: the language may change after the panel was made.
        m_anno.set_text(kSpeechLabel + k,
                        row.line ? ui::tr("options.speech.line." + std::string(audio::kSpeechLines[*row.line].name))
                        : row.kind == audio::kSpeechRoutes ? ui::tr("options.speech.routes")
                                                           : text("SPEECHKIND", row.kind - 1U));
        m_anno.set_selected(kSpeechBox + k, state == audio::SpeechState::On);
        m_anno.set_visible(kSpeechHalf + k, state == audio::SpeechState::Partly);
        // A name without a mark switches its row like the lamp.
        m_anno.set_hidden(kSpeechOpen + k, !opening);
        m_anno.set_no_select(kSpeechOpen + k, !opening && !a.speech[0]);
        const char* mark = row.kind == m_speech_open ? "open1602:speech_open" : "open1602:speech_closed";
        if (const auto icon = ui::package_icon_sprite(mark)) {
            m_anno.set_graphic(kSpeechOpen + k, *icon, 0);
        }
        for (const std::int32_t id : {kSpeechBox + k, kSpeechHalf + k}) {
            m_anno.set_faded(id, !a.speech[0]);  // faded and not clickable while all are off
        }
        m_anno.set_no_select(kSpeechBox + k, !a.speech[0]);
        const std::int32_t indent = row.line ? kSpeechIndent : 0;
        for (const std::int32_t id : {kSpeechBox + k, kSpeechLabel + k}) {
            if (const auto at = m_anno.position(id)) {
                m_anno.set_position(id, (*at)[0] + indent - m_speech_indent[r], (*at)[1]);
            }
        }
        m_speech_indent[r] = indent;
        if (const assets::Gadget* label = m_anno.layout().find(kSpeechLabel + k)) {
            m_anno.set_fit(kSpeechLabel + k, true, label->size[0] - indent - (opening ? kSpeechMarkRoom : kSpeechEdge));
        }
    }
    const bool scrolls = rows.size() > kSpeechRows;
    m_anno.set_visible(kSpeechDown, scrolls);
    m_anno.set_visible(kSpeechUp, scrolls);
    m_anno.set_inactive(kSpeechUp, m_speech_first == 0);
    m_anno.set_inactive(kSpeechDown, m_speech_first + kSpeechRows >= rows.size());
    m_anno.set_selected(kVideoSwitch, !a.video[0]);
    m_anno.set_selected(kVideoBox, a.video[1] || a.video[2]);
    m_anno.set_selected(kVideoBox + 1, a.video[5]);
    m_anno.set_selected(kVideoBox + 2, a.video[7]);
    for (std::int32_t i = 0; i < 3; ++i) {
        m_anno.set_faded(kVideoBox + i, !a.video[0]);
        m_anno.set_no_select(kVideoBox + i, !a.video[0]);
    }
}

std::vector<OptionsEvent> OptionsPanel::mouse(std::int32_t x, std::int32_t y, bool down, OptionsModel& model) {
    std::vector<OptionsEvent> out;
    audio::AudioSettings& a = model.audio;
    const auto audio_changed = [&] { out.push_back(OptionsEvent{OptionsEvent::Kind::Audio}); };
    for (const ui::PanelEvent& e : panel().mouse(x, y, down)) {
        if (e.kind == ui::PanelEvent::Kind::Slid) {
            // Sent every frame while the slider is held: only a new value is passed on, and only
            // as a live change, so that the settings are written once when it is let go.
            std::int32_t* volume = e.id == kMusicSlider     ? &a.music_volume
                                   : e.id == kEffectsSlider ? &a.effect_volume
                                                            : nullptr;
            if (volume != nullptr) {
                const std::int32_t now = m_musik.slider(e.id, 0, -kMinVolume) + kMinVolume;
                if (now != *volume) {
                    *volume = now;
                    m_volume_unsaved = true;
                    out.push_back(OptionsEvent{OptionsEvent::Kind::Audio, 1});
                }
            }
            continue;
        }
        if (e.kind != ui::PanelEvent::Kind::Clicked) {
            continue;
        }
        switch (m_page) {
            case Page::Root:
                if (e.id == kPageDisk) {
                    m_page = Page::Disk;
                } else if (e.id == kPageMusik) {
                    m_page = Page::Musik;
                } else if (e.id == kPageAnno) {
                    m_page = Page::Anno;
                } else if (e.id == kMission) {
                    model.mission_window = !model.mission_window;
                    out.push_back(OptionsEvent{OptionsEvent::Kind::MissionWindow});
                } else if (e.id == kWindowRow || e.id == kFullscreenRow) {
                    model.fullscreen = e.id == kFullscreenRow;
                    out.push_back(OptionsEvent{OptionsEvent::Kind::Fullscreen, model.fullscreen ? 1U : 0U});
                } else if (e.id == kDisplayRow || e.id == kMonitor) {
                    out.push_back(OptionsEvent{OptionsEvent::Kind::Display});
                }
                break;
            case Page::Disk:
                if (e.id >= kSlotFrame && e.id < kSlotFrame + static_cast<std::int32_t>(m_slot_rows_shown)) {
                    // Choosing a slot starts typing its name.
                    const std::size_t slot = m_slot_first + static_cast<std::size_t>(e.id - kSlotFrame);
                    if (slot >= model.slot_names.size()) {
                        break;
                    }
                    stop_editing();
                    m_renamed = false;
                    const bool again = std::exchange(m_tapped, true) && m_slot == slot;
                    m_slot = slot;
                    if (slot < model.reserved_slots) {
                        break;  // lastgame: chosen to load, not named
                    }
                    if (ui::steppers() && !again && !model.slot_names[slot].empty()) {
                        break;  // a finger's first tap: to load it or save over it
                    }
                    m_name = model.slot_names[m_slot];
                    m_new_slot = m_name.empty();
                    m_caret.reset();
                    m_editing = true;
                    m_renamed = true;
                } else if (e.id == m_slots_up && m_slot_first > 0) {
                    --m_slot_first;
                } else if (e.id == m_slots_down && m_slot_first + m_slot_rows_shown < model.slot_names.size()) {
                    ++m_slot_first;
                } else if (e.id == kSave && m_slot >= model.reserved_slots) {
                    const std::string name = m_renamed ? m_name : model.slot_names[m_slot];
                    stop_editing();
                    m_renamed = false;
                    out.push_back(OptionsEvent{OptionsEvent::Kind::Save, m_slot, name, m_then_quit});
                } else if (e.id == kLoad) {
                    stop_editing();
                    m_renamed = false;  // the name typed is not kept without saving (U-037)
                    m_then_quit = false;
                    out.push_back(OptionsEvent{OptionsEvent::Kind::Load, m_slot});
                } else if (e.id == kQuit) {
                    stop_editing();
                    m_then_quit = false;
                    out.push_back(OptionsEvent{OptionsEvent::Kind::Quit});
                }
                break;
            case Page::Musik:
                if (e.id == kListDown && m_list_first + kTrackRows < model.tracks.size()) {
                    ++m_list_first;
                } else if (e.id == kListUp && m_list_first > 0) {
                    --m_list_first;
                } else if (e.id == kMusicLess || e.id == kMusicMore) {
                    a.music_volume =
                        std::clamp(a.music_volume + (e.id == kMusicMore ? kVolumeStep : -kVolumeStep), kMinVolume, 0);
                    audio_changed();
                } else if (e.id == kEffectsLess || e.id == kEffectsMore) {
                    a.effect_volume = std::clamp(a.effect_volume + (e.id == kEffectsMore ? kVolumeStep : -kVolumeStep),
                                                 kMinVolume, 0);
                    audio_changed();
                } else if (e.id == kSequential || e.id == kRandom) {
                    a.random_music = e.id == kRandom;
                    audio_changed();
                } else if (e.id == kTest) {
                    out.push_back(OptionsEvent{OptionsEvent::Kind::TestEffects});
                } else if (e.id == kMusicSwitch) {
                    a.music = !a.music;
                    audio_changed();
                } else if (e.id == kEffectsSwitch) {
                    a.effects = !a.effects;
                    audio_changed();
                } else if (e.id >= kTrackBox && e.id < kTrackBox + static_cast<std::int32_t>(kTrackRows)) {
                    const std::size_t t = m_list_first + static_cast<std::size_t>(e.id - kTrackBox);
                    if (t < model.tracks.size()) {
                        set_track_enabled(a, model.tracks[t], !track_enabled(a, model.tracks[t]));
                        audio_changed();
                    }
                } else if (e.id >= kTrackFrame && e.id < kTrackFrame + static_cast<std::int32_t>(kTrackRows)) {
                    const std::size_t t = m_list_first + static_cast<std::size_t>(e.id - kTrackFrame);
                    if (t < model.tracks.size()) {
                        set_track_enabled(a, model.tracks[t], true);
                        audio_changed();
                        out.push_back(OptionsEvent{OptionsEvent::Kind::PlayTrack, 0, model.tracks[t]});
                    }
                }
                break;
            case Page::Anno:
                if (e.id == kSpeechSwitch) {
                    a.speech[0] = !a.speech[0];
                    audio_changed();
                } else if (const auto name = speech_row(e.id, kSpeechOpen); name && opens(*name)) {
                    open_kind(name->kind);
                } else if (const auto row = name ? name : speech_row(e.id, kSpeechBox); row && a.speech[0]) {
                    if (row->line) {
                        audio::toggle_line(a, *row->line);
                    } else {
                        audio::toggle_kind(a, row->kind);
                    }
                    audio_changed();
                } else if (e.id == kSpeechUp || e.id == kSpeechDown) {
                    wheel(e.id == kSpeechUp ? 1 : -1, model);
                } else if (e.id == kVideoSwitch) {
                    a.video[0] = !a.video[0];
                    audio_changed();
                } else if (e.id == kVideoBox && a.video[0]) {
                    const bool on = !(a.video[1] || a.video[2]);
                    a.video[1] = on;  // kinds 1 and 2 share the box
                    a.video[2] = on;
                    audio_changed();
                } else if ((e.id == kVideoBox + 1 || e.id == kVideoBox + 2) && a.video[0]) {
                    const std::size_t k = e.id == kVideoBox + 1 ? 5 : 7;
                    a.video[k] = !a.video[k];
                    audio_changed();
                }
                break;
        }
    }
    if (m_volume_unsaved && m_musik.held() != kMusicSlider && m_musik.held() != kEffectsSlider) {
        m_volume_unsaved = false;
        audio_changed();  // let go: now it is saved
    }
    return out;
}

bool OptionsPanel::wheel(std::int32_t notches, const OptionsModel& model) {
    const auto scroll = [notches](std::size_t& first, std::size_t count, std::size_t rows) {
        first = ui::wheel_scroll(first, count, rows, notches);
    };
    switch (m_page) {
        case Page::Disk:
            scroll(m_slot_first, model.slot_names.size(), m_slot_rows_shown);
            return true;
        case Page::Musik:
            scroll(m_list_first, model.tracks.size(), kTrackRows);
            return true;
        case Page::Anno:
            scroll(m_speech_first, speech_rows().size(), kSpeechRows);
            return true;
        case Page::Root:
            break;
    }
    return false;
}

bool OptionsPanel::holding_quit() const {
    return m_page == Page::Disk && m_disk.held() == kQuit && m_disk.hovered() == kQuit;
}

std::optional<std::string> OptionsPanel::help(const std::vector<std::string>& leiste, const OptionsModel& model) {
    const auto id = panel().hovered();
    if (m_then_quit && m_page == Page::Disk) {
        // As long as saving ends the game the status bar says so; only what a savegame holds goes first.
        const std::size_t slot = id && *id >= kSlotFrame && *id < kSlotFrame + 12
                                     ? m_slot_first + static_cast<std::size_t>(*id - kSlotFrame)
                                     : model.slot_details.size();
        if (slot >= model.slot_details.size() || model.slot_details[slot].empty()) {
            return ui::tr("notice.save_then_quit");
        }
    }
    if (!id) {
        return std::nullopt;
    }
    std::optional<std::size_t> line;
    const audio::AudioSettings& a = model.audio;
    switch (m_page) {
        case Page::Root:
            if (*id == kPageDisk) {
                line = 177;
            } else if (*id == kPageMusik) {
                line = 178;
            } else if (*id == kPageAnno) {
                line = 179;
            } else if (*id == kMission) {
                line = 181;
            } else if (*id == kWindowRow || *id == kFullscreenRow) {
                return ui::tr("display.mode");  // the original's line 180 names its resolutions
            } else if (*id == kDisplayRow || *id == kMonitor) {
                return ui::tr("display.title");
            }
            break;
        case Page::Disk:
            if (*id == kSave) {
                line = 173;
            } else if (*id == kLoad) {
                line = 172;
            } else if (*id == kQuit) {
                if (model.quick_quit) {
                    return ui::tr("display.quit_game.hint");
                }
                line = 174;
            } else if (*id >= kSlotHumans && *id < kSlotHumans + 12) {
                line = 176;
            } else if (*id >= kSlotFrame && *id < kSlotFrame + 12) {
                const std::size_t i = m_slot_first + static_cast<std::size_t>(*id - kSlotFrame);
                if (i < model.slot_details.size() && !model.slot_details[i].empty()) {
                    return model.slot_details[i];  // Open1602: what the savegame holds
                }
                line = 175;
            } else if (*id == m_slots_up || *id == m_slots_down) {
                line = 182;  // the music list's "scroll the list"
            }
            break;
        case Page::Musik:
            if (*id == kListDown || *id == kListUp) {
                line = 182;
            } else if (*id >= kMusicLess && *id <= kEffectsSlider) {
                line = 183 + static_cast<std::size_t>(*id - kMusicLess);
            } else if (*id == kSequential) {
                line = 189;
            } else if (*id == kRandom) {
                line = 190;
            } else if (*id == kTest) {
                line = 191;
            } else if (*id == kMusicSwitch) {
                line = a.music ? 192 : 193;
            } else if (*id == kEffectsSwitch) {
                line = a.effects ? 194 : 195;
            } else if (*id >= kTrackBox && *id < kTrackBox + static_cast<std::int32_t>(kTrackRows)) {
                const std::size_t t = m_list_first + static_cast<std::size_t>(*id - kTrackBox);
                line = t < model.tracks.size() && track_enabled(a, model.tracks[t]) ? 197 : 198;
            } else if (*id >= kTrackFrame && *id < kTrackFrame + static_cast<std::int32_t>(kTrackRows)) {
                line = 196;
            }
            break;
        case Page::Anno:
            if (*id == kSpeechSwitch) {
                line = a.speech[0] ? 236 : 237;
            } else if (const auto name = speech_row(*id, kSpeechOpen); name && opens(*name)) {
                return ui::tr(name->kind == m_speech_open ? "options.speech.close" : "options.speech.open");
            } else if (const auto row = name ? name : speech_row(*id, kSpeechBox)) {
                if (row->line) {
                    return ui::tr(audio::line_on(a, *row->line) ? "options.speech.line_off" : "options.speech.line_on");
                }
                line = audio::speech_state(a, row->kind) == audio::SpeechState::On ? 234 : 235;
            } else if (*id == kSpeechUp || *id == kSpeechDown) {
                return ui::tr("options.speech.scroll");
            } else if (*id == kVideoSwitch) {
                line = a.video[0] ? 230 : 231;
            } else if (*id >= kVideoBox && *id < kVideoBox + 3) {
                line = m_anno.selected(*id) ? 228 : 229;
            }
            break;
    }
    if (!line || *line >= leiste.size()) {
        return std::nullopt;
    }
    return leiste[*line];
}

void OptionsPanel::type(std::string_view text) {
    if (!m_editing) {
        return;
    }
    constexpr std::size_t kMaxName = 18;  // the original's limit (with 0x13)
    std::string typed;
    for (const char c : text) {
        if (static_cast<unsigned char>(c) >= 0x20) {
            typed.push_back(c);
        }
    }
    m_caret.insert(m_name, typed, kMaxName);
}

std::string OptionsPanel::selected_text() const {
    if (!m_editing) {
        return {};
    }
    const auto [first, last] = m_caret.selection(m_name);
    return m_name.substr(first, last - first);
}

std::optional<OptionsEvent> OptionsPanel::key(int key) {
    if (!m_editing || m_caret.edit(m_name, key)) {
        return std::nullopt;
    }
    if (key == 13) {
        m_editing = false;
        if (m_new_slot && !m_name.empty()) {
            // Open1602: a new savegame is saved with its name; a renamed one waits for "Sichern".
            m_renamed = false;
            return OptionsEvent{OptionsEvent::Kind::Save, m_slot, m_name, m_then_quit};
        }
    } else if (key == 27) {
        m_editing = false;  // the name typed is dropped
        m_renamed = false;
    }
    return std::nullopt;
}

}  // namespace o1602::app
