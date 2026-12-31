// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: how the game stands: its end, the rating, high scores and campaigns.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "map_viewer.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/high_scores.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

sim::GameOutcome MapViewer::local_outcome() const {
    const sim::Player* p = m_state->world.player(m_local_player);
    if (p != nullptr && p->won) {
        return sim::GameOutcome::Won;
    }
    if ((p != nullptr && p->status == sim::PlayerStatus::Defeated) || m_state->world.game_end()) {
        return sim::GameOutcome::Lost;
    }
    return sim::GameOutcome::Left;
}

std::size_t MapViewer::humans() const {
    std::size_t n = 0;
    for (const sim::Player& p : m_state->world.players()) {
        n += p.role == sim::PlayerRole::Human && p.status != sim::PlayerStatus::Absent ? 1U : 0U;
    }
    return n;
}

void MapViewer::check_end_screen(std::uint64_t now) {
    if (!m_hud) {
        return;
    }
    const auto outcome = m_events.end_screen_due(now, m_video->busy(), m_state->simulation.paused());
    // Never in the tutorial (mission 0): it goes on.
    if (!outcome || sim::game_identity(m_state->world).mission_number == 0) {
        return;
    }
    show_end_screen(*outcome, false);
}

void MapViewer::show_end_screen(sim::GameOutcome outcome, bool view_only, bool every_player) {
    if (!m_hud) {
        return;
    }
    sim::EndScreenSummary summary = sim::end_screen_summary(m_state->world, m_buildings, m_local_player, outcome);
    if (!view_only && !summary.team_plays) {
        m_events.end_screen_shown();  // else another one follows when the team wins or loses
    }
    m_hud->open_end_screen(std::move(summary), view_only, every_player);
}

bool MapViewer::live_rating() const {
    // The sheets of a running game whose every player can be chosen go on with the game
    // (EndScreen::choosing): a spectator's alone too, a multiplayer game's always.
    return m_hud && m_hud->end_screen_active() && m_hud->end_screen().view_only() && m_hud->end_screen().choosing();
}

void MapViewer::refresh_rating(std::uint64_t now) {
    // Once a second, as the info panel's figures.
    if (!live_rating() || (now < m_rating_ms + 1000 && now >= m_rating_ms)) {
        return;
    }
    m_rating_ms = now;
    m_hud->refresh_end_screen(
        sim::end_screen_summary(m_state->world, m_buildings, m_local_player, m_hud->end_screen().summary().outcome));
}

sim::GameIdentity MapViewer::game_identity() const {
    sim::GameIdentity game = sim::game_identity(m_state->world);
    // The campaign and part as the menu has them, not the file's header (campaign_part_of); a
    // savegame exported as .gam and loaded again keeps no header, only the game id.
    if (m_campaign_part) {
        game.campaign = m_campaign_part->campaign;
        game.ranking = m_campaign_part->part;
    }
    // A test game of the editor counts for no list either.
    // Nor does a match, with money and buildings of its own.
    game.edited = game.edited || (m_test_play && m_test_play->running) || match_game();
    return game;
}

bool MapViewer::match_game() const {
    const std::vector<sim::Player>& players = m_state->world.players();
    return std::ranges::any_of(players, [](const sim::Player& p) { return p.team != 0; }) &&
           std::ranges::all_of(players, [](const sim::Player& p) { return p.mission == sim::kNoMission; });
}

void MapViewer::update_high_scores(sim::PlayerId defeated) {
    const sim::GameIdentity game = game_identity();
    const std::filesystem::path name = high_score_file(game, m_campaign_labels, humans() > 1);
    if (name.empty()) {
        return;
    }
    // Open1602's own list in the data folder; the first line starts from the original's (only read).
    const std::filesystem::path own = data_folder() / "scores" / name;
    auto bytes = annokit::core::read_file(own);
    if (!bytes) {
        const std::u8string relative = (std::filesystem::path(u8"Szenes") / name).generic_u8string();
        if (const auto original = m_game.resolve(std::string(relative.begin(), relative.end()))) {
            bytes = annokit::core::read_file(*original);
        }
    }
    std::vector<assets::HighScore> scores;
    if (bytes) {
        scores =
            assets::parse_high_scores(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }
    bool changed = false;
    for (std::size_t i = 0; i < m_state->world.players().size(); ++i) {
        const sim::Player& p = m_state->world.players()[i];
        const auto id = static_cast<sim::PlayerId>(i);
        if (p.role != sim::PlayerRole::Human || (p.status != sim::PlayerStatus::Playing && id != defeated)) {
            continue;  // computers never enter the list
        }
        assets::HighScore entry;
        entry.name = p.name;
        entry.points = sim::player_score(m_state->world, m_buildings, id);
        entry.stars = game.ranking == sim::GameIdentity::kNone ? 0 : game.ranking;
        entry.game_id = game.game_id;
        changed = assets::insert_high_score(scores, std::move(entry)).has_value() || changed;
    }
    if (!changed) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(own.parent_path(), ec);
    const std::string text = assets::write_high_scores(scores);
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    if (auto status = annokit::core::write_file_atomic(own, std::span<const std::uint8_t>(data, text.size()));
        !status) {
        std::fprintf(stderr, "high scores: %s\n", status.error().message.c_str());
    }
}

void MapViewer::record_progress() {
    const sim::Player* local = m_state->world.player(m_local_player);
    // A map played as a match (sim::apply_match) was not won by its mission.
    if (local == nullptr || !local->won || humans() != 1 || match_game()) {
        return;
    }
    // Open1602 keeps it in its own file instead of Game.dat.
    const std::filesystem::path file = data_folder() / "progress.cfg";
    assets::CampaignProgress progress;
    if (auto bytes = annokit::core::read_file(file)) {
        progress =
            assets::parse_progress(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }
    if (const auto& part = m_state->world.campaign_part()) {
        record_campaign_part(progress, *part);
    }
    const sim::GameIdentity game = game_identity();
    if (progress.ends_campaigns(game.campaign, game.ranking, game.mission_number)) {
        m_video->follow(assets::kCampaignsEndVideo);  // after the success video, whatever the switches
    }
    if (progress.record_win(game.campaign, game.ranking, game.mission_number) || m_state->world.campaign_part()) {
        const std::string text = assets::write_progress(progress);
        const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
        if (auto status = annokit::core::write_file_atomic(file, std::span<const std::uint8_t>(data, text.size()));
            !status) {
            std::fprintf(stderr, "progress: %s\n", status.error().message.c_str());
        }
    }
}

void MapViewer::record_campaign_part(assets::CampaignProgress& progress, const sim::World::CampaignPart& part) {
    progress.record_package_win(part.campaign, part.part);
    assets::CampaignCarry carry;
    if (const sim::Player* local = m_state->world.player(m_local_player)) {
        carry.money = local->money;
    }
    if (sim::ScriptHost* scripts = m_state->simulation.scripts()) {
        for (sim::ScriptState& s : scripts->save_states()) {
            // The part's script keeps the table: the scenario's own, or the one saved in its map.
            if (!s.campaign.empty()) {
                carry.table = std::move(s.campaign);
            }
        }
    }
    const std::filesystem::path file =
        data_folder() / "campaigns" / assets::campaign_carry_file(part.campaign, part.part);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (auto status = annokit::core::write_file_atomic(file, assets::write_campaign_carry(carry)); !status) {
        std::fprintf(stderr, "campaign: %s\n", status.error().message.c_str());
    }
}

}  // namespace o1602::app
