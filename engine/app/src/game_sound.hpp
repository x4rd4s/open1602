// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sounds of a running game: turns the simulation's events, the scenery's
// sounds and the player's orders into effects, voice messages and music, and feeds the device.
// Each computer plays its own sounds; nothing here changes the game.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "message_table.hpp"

#include "annokit/platform/audio_output.hpp"
#include "annokit/video/smacker.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/package_sounds.hpp"
#include "o1602/audio/game_audio.hpp"
#include "o1602/audio/package_music.hpp"
#include "o1602/render/ambient.hpp"
#include "o1602/sim/simulation.hpp"

namespace o1602::app {

class GameSound {
public:
    /// Opens the sound device; without one (or with neither sound nor music wanted) the game stays
    /// silent and every call does nothing.
    GameSound(const assets::GameDirectory& game, bool effects, bool music);
    ~GameSound();
    GameSound(const GameSound&) = delete;
    GameSound& operator=(const GameSound&) = delete;

    [[nodiscard]] bool active() const noexcept { return m_output != nullptr; }

    /// Where world tiles are on screen this frame: the offset from the middle of the view in view
    /// half sizes (-1 .. 1 on screen), the view's size in pixels and how far the scenery is heard
    /// (audio::scenery_reach).
    using Locator = std::function<std::pair<float, float>(double tile_x, double tile_y)>;
    void set_view(Locator locate, float width_px, float height_px, audio::SceneryReach reach = {});
    /// Whether the local player may hear what happens at a world tile (Rules::map_visibility: not
    /// where they do not see now). Unset: everywhere.
    using Audible = std::function<bool(double tile_x, double tile_y)>;
    void set_audible(Audible audible) { m_audible = std::move(audible); }

    /// A sound at a world tile (WAV_* number).
    void at(audio::SampleId sample, double tile_x, double tile_y);
    /// A sound with variants (`sample` + 0 .. variants - 1).
    void at(audio::SampleId sample, std::uint8_t variants, double tile_x, double tile_y);
    /// A click on the panel.
    void click();

    /// The settings of the sounds (the panel MUSIK and ANNO); switching sound or music on opens
    /// the device if the game started without it. These are the player's choices, as saved:
    /// --no-sound and --no-music silence only this run and never show up here.
    [[nodiscard]] const audio::AudioSettings& settings() const noexcept { return m_settings; }
    void set_settings(const audio::AudioSettings& settings);
    /// The music of the content packages, after MUSIC8's tracks (docs/modding/sounds.md); the music
    /// starts anew with them.
    void set_package_music(std::vector<audio::MusicTrack> tracks);
    /// The sounds of the packages (sounds.toml), decoded once beside the game; buildings and figures
    /// play them by their numbers as soon as all are there. A file that cannot be decoded stays silent, with a line in
    /// the log.
    void set_package_sounds(std::span<const assets::PackageSound> sounds);
    /// Titles of the music (empty without device) and the one playing now.
    [[nodiscard]] std::vector<std::string> tracks() const;
    [[nodiscard]] std::string playing() const;
    void play_track(const std::string& title);
    /// The test sound of the effects' volume, in the middle of the view.
    void test_effects();
    /// A message for the local player at a world tile (nothing: no place), about another player
    /// (a rival's new city or ship; nothing: the local player), with a text of its own for the
    /// status bar (empty: the original's) and without its voice if `voice` is off; about a `ship`
    /// it follows. A repeat speaks and slows the game only as audio::MessageLog says. Returns its flags.
    std::uint16_t message(MessageId message, std::optional<std::pair<double, double>> tile = std::nullopt,
                          std::optional<sim::PlayerId> about = std::nullopt, std::string_view text = {},
                          bool voice = true, std::optional<std::uint32_t> ship = std::nullopt);
    /// One of `count` voices from `base` (every second file), without a message (the menu).
    void speak(std::uint16_t base, std::uint8_t count);
    /// Stops the voice speaking and those waiting (closing the tutorial, _MaxstreamStop).
    void stop_voices();
    /// Hears every message with its flags (the status bar's icons in the colour of `about`, its own
    /// text, normal speed). A repeat (`renewed`) moves the icon it renews from the tile `was`.
    using Listener =
        std::function<void(MessageId message, std::uint16_t flags, std::optional<std::pair<double, double>> tile,
                           std::optional<sim::PlayerId> about, std::string_view text, bool renewed,
                           std::optional<std::pair<double, double>> was)>;
    void set_listener(Listener listener) { m_listener = std::move(listener); }
    /// What the messages play (the mods' messages among them); without: the original's. Outlives this.
    void set_messages(const MessageTable* messages) noexcept {
        m_messages = messages != nullptr ? messages : &MessageTable::original();
    }

    /// Messages pick their videos when `check` says the number can be played (without: never).
    void set_video_check(std::function<bool(std::uint16_t)> check) { m_voices.set_video_check(std::move(check)); }
    /// The video a message asked for, once.
    [[nodiscard]] std::optional<std::uint16_t> take_video() noexcept { return m_voices.take_video(); }
    /// A video starts: its tracks, decoded beforehand (VideoPlayer), play at
    /// the effects' volume, the music stops, voices and music wait until stop_video().
    void start_video(const std::vector<std::shared_ptr<const annokit::audio::Pcm>>& tracks);
    void stop_video();

    // Events of the simulation that sound, for the local player `local`.
    void construction(const sim::World& world, const std::vector<sim::ConstructionEvent>& events);
    void combat(const sim::World& world, const assets::FigureTable& figures,
                const std::vector<sim::MilitaryEvent>& events, sim::PlayerId local, std::uint64_t game_ms);
    void ships(const sim::World& world, const assets::FigureTable& figures, const std::vector<sim::ShipEvent>& events,
               sim::PlayerId local, std::uint64_t game_ms);
    /// Birds and surf: only within the scenery's reach, and at most one of each per frame, as the
    /// original plays at most one sound per figure type and pass.
    void scenery(const std::vector<render::AmbientSound>& sounds);
    /// Rain on the roofs (audio::rain_loop) at `strength` (0: silent), at the effects' volume.
    void set_rain(float strength);
    /// A thunderclap at `volume` (0 .. 1 of the effects' volume), panned by `pan` (-1 .. 1); a `near`
    /// one cracks first.
    void thunder(bool near, float volume, float pan);
    /// Work and animal sounds (AnimSmp) of the figures on screen: once per cycle of an animation
    /// and figure type, at the first figure of that type in view, only at normal speed.
    /// Figures outside `drawn` are passed over unlooked at.
    void figures(const std::vector<const std::vector<render::FigureInstance>*>& lists,
                 const std::vector<render::EffectFigure>& effects, const assets::FigureTable& table,
                 std::uint64_t game_ms, std::uint32_t speed, const render::TileBox& drawn = {});
    /// Move or attack order for a ship (true) or soldiers at a tile. Off screen it is heard only
    /// with set_offscreen_orders, in the middle.
    void order(bool ship, bool attack, double tile_x, double tile_y);
    /// Whether a unit off screen answers an order (DisplaySettings::offscreen_orders).
    void set_offscreen_orders(bool on) noexcept { m_offscreen_orders = on; }

    /// Every frame: plays what was asked for, the next voice, the music, and tops up the device.
    void frame(std::uint64_t game_ms, std::uint32_t real_ms);
    /// Before a known pause of the frames (loading a game, a zoom level, a video): fills the
    /// device's queue for longer.
    void prefill();
    /// How long the device plays what it holds now: a sound started now is heard that much later.
    [[nodiscard]] std::uint32_t queued_ms() const noexcept;

private:
    /// One of the variants of `sample` (`sample` + 0 .. variants - 1), in turn.
    audio::SampleId variant(audio::SampleId sample, std::uint8_t variants);
    [[nodiscard]] bool heard(double tile_x, double tile_y) const;
    /// Opens the device and the music; false without a device.
    bool open_device();
    /// The settings as they sound: the player's, less what the command line switched off.
    [[nodiscard]] audio::AudioSettings audible() const noexcept;
    /// Hands the audible settings to effects, voices and music.
    void apply();
    /// Hands the packages' sounds to the effects once they are all decoded.
    void take_package_sounds();
    /// A sound of the weather, made beside the game when first asked for; nullptr until it is there.
    struct WeatherSound {
        std::shared_ptr<audio::SoundLoader::Job> job;
        std::shared_ptr<const annokit::audio::Pcm> pcm;
    };
    const std::shared_ptr<const annokit::audio::Pcm>& made(WeatherSound& sound,
                                                           const std::function<annokit::audio::Pcm()>& make);
    /// Plays the claps whose sound is there.
    void clap();
    /// Mixes until the device holds `ms` of sound.
    void top_up(std::uint32_t ms);

    const assets::GameDirectory* m_game;
    std::unique_ptr<annokit::platform::AudioOutput> m_output;
    annokit::audio::Mixer m_mixer;
    audio::SoundBank m_bank;
    audio::Effects m_effects;
    audio::Voices m_voices;
    audio::MessageLog m_log;
    std::uint64_t m_game_ms = 0;  ///< the game time of the last frame, for m_log
    std::unique_ptr<audio::Music> m_music;
    std::vector<audio::MusicTrack> m_package_music;
    std::vector<assets::PackageSound> m_package_sounds;
    audio::SoundLoader m_loader;                                           ///< the packages' and the weather's sounds
    std::vector<std::shared_ptr<audio::SoundLoader::Job>> m_package_jobs;  ///< as m_package_sounds
    audio::AudioSettings m_settings;
    bool m_allow_effects = true;  ///< false with --no-sound
    bool m_allow_music = true;    ///< false with --no-music
    Locator m_locate;
    Audible m_audible;
    bool m_offscreen_orders = true;
    Listener m_listener;
    const MessageTable* m_messages = &MessageTable::original();
    float m_view_w = 1024.0F;
    float m_view_h = 768.0F;
    audio::SceneryReach m_reach;
    std::uint32_t m_variant = 0;  ///< own counter for the variants: no game random numbers (S-112)
    std::vector<std::int16_t> m_buffer;
    std::uint32_t m_queue_ms = 50;  ///< what the device holds now (kQueueMs, more after a slow frame)
    std::vector<annokit::audio::Mixer::VoiceId> m_video_voices;
    bool m_video = false;
    std::map<std::pair<std::uint16_t, std::uint8_t>, std::uint64_t> m_cycles;
    /// The weather's sounds, made when first heard; the rain's loop playing (kNoVoice: none).
    WeatherSound m_rain;
    std::array<WeatherSound, 4> m_thunder;                                     ///< near, near, far, far
    std::vector<std::pair<std::size_t, annokit::audio::PlayOptions>> m_claps;  ///< of m_thunder, to play
    annokit::audio::Mixer::VoiceId m_rain_voice = annokit::audio::Mixer::kNoVoice;
    std::uint32_t m_thunder_variant = 0;  ///< figure, anim -> last cycle heard
};

}  // namespace o1602::app
