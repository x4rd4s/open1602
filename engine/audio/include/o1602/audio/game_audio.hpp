// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sounds of the game as the original plays them: effects at a place on the
// screen, the voice messages and the music. Audio is presentation only: it follows the simulation's
// events and the camera, draws from its own random numbers (the original takes the game's rand(),
// S-112) and never changes the game.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "annokit/audio/mixer.hpp"

#include "o1602/audio/package_music.hpp"
#include "o1602/audio/sound_bank.hpp"
#include "o1602/audio/sound_loader.hpp"

namespace o1602::audio {

// ---- Effects -------------------------------------------------------------------------------------

/// The original's sound numbers (WAV_* of the .cod files, 0..91).
using SampleId = std::uint16_t;
inline constexpr std::size_t kSampleCount = 93;  ///< the original's 92 and Open1602's kWavBakery
inline constexpr SampleId kWavNothing = 0;
inline constexpr SampleId kWavDeadGuy = 11;        ///< a unit killed
inline constexpr SampleId kWavSelect = 34;         ///< a click on the panel
inline constexpr SampleId kWavEvent = 35;          ///< a message without voice
inline constexpr SampleId kWavSoldierAttack = 73;  ///< + 0..5
inline constexpr SampleId kWavShipAttack = 79;     ///< + 0..3
inline constexpr SampleId kWavSoldierMove = 83;    ///< + 0..3
inline constexpr SampleId kWavShipMove = 87;       ///< + 0..4
/// Open1602 (D-001): SAMPLES/Backer.wav, which the original never loads, for the bakery that names
/// the undefined WAV_BAECKER (assets::fixes::kBakerySound).
inline constexpr SampleId kWavBakery = 92;
inline constexpr SampleId kWavTest = 57;  ///< "Test" of the effects' volume: the hunting lodge's horn (jagdhtte.wav)

/// File of a sound relative to the game directory ("SAMPLES/kanone5.wav"), nothing for the
/// numbers the original leaves silent (GameInit).
[[nodiscard]] std::optional<std::string> sample_file(SampleId id);
/// The sound numbers that play SAMPLES/`name`.wav (case ignored; some files have two), none for a
/// name that is no file of the original's.
[[nodiscard]] std::vector<SampleId> samples_named(std::string_view name);

/// The quietest volume of the settings (1/100 dB; 0 is the loudest).
inline constexpr std::int32_t kMinVolume = -4000;

/// Volume in the original's unit, 1/100 dB of attenuation (kMinVolume .. 0), as a gain.
[[nodiscard]] float gain_of(std::int32_t centibel) noexcept;
/// A volume of the settings as a gain: as gain_of, but the slider's lowest step is silent.
/// Open1602: the original's lowest step is -40 dB, quiet but still heard.
[[nodiscard]] float setting_gain(std::int32_t centibel) noexcept;

/// The kinds of messages the voice and video options switch: 0 (all) and the original's seven of
/// [SPEECHKIND], then Open1602's own.
inline constexpr std::size_t kMessageKinds = 9;
/// Open1602: „Überprüft Eure Handelsrouten!“ (MELDUNG 0x5D) gets a switch of its own; the
/// original gives it kind 0, which only the master switch mutes.
inline constexpr std::uint8_t kSpeechRoutes = 8;

/// One line of the voice options below its kind: the messages `first` .. `last` (MELDUNG numbers)
/// are switched together.
struct SpeechLine {
    std::uint8_t kind;
    std::uint16_t first;
    std::uint16_t last;
    std::string_view name;  ///< in the settings file and the texts ("options.speech.line.<name>")
};
/// Open1602: the voice messages that can be switched one by one, by kind in the order shown. Trade
/// and the trade routes have one message each and need no lines; the end of a game keeps to the
/// master switch.
inline constexpr auto kSpeechLines = std::to_array<SpeechLine>({
    SpeechLine{1, 0x01, 0x01, "plague"},
    SpeechLine{1, 0x02, 0x02, "fire"},
    SpeechLine{1, 0x03, 0x03, "drought"},
    SpeechLine{1, 0x04, 0x04, "curse"},
    SpeechLine{1, 0x2A, 0x2A, "crops"},
    SpeechLine{1, 0x2B, 0x2B, "ore"},
    SpeechLine{1, 0x2C, 0x2C, "gold"},
    SpeechLine{1, 0x2D, 0x2D, "vein_exhausted"},
    SpeechLine{1, 0x2E, 0x2E, "treasure"},
    SpeechLine{1, 0x2F, 0x2F, "natives"},
    SpeechLine{1, 0x30, 0x30, "pirates"},
    SpeechLine{1, 0x31, 0x31, "monument"},
    SpeechLine{1, 0x32, 0x32, "triumphal_arch"},
    SpeechLine{2, 0x11, 0x1E, "inhabitants"},
    SpeechLine{2, 0x33, 0x33, "hunger"},
    SpeechLine{2, 0x34, 0x34, "no_food"},
    SpeechLine{2, 0x35, 0x35, "no_tobacco"},
    SpeechLine{2, 0x36, 0x36, "no_spices"},
    SpeechLine{2, 0x37, 0x37, "no_cocoa"},
    SpeechLine{2, 0x38, 0x38, "no_alcohol"},
    SpeechLine{2, 0x39, 0x39, "no_cloth"},
    SpeechLine{2, 0x3A, 0x3A, "no_clothing"},
    SpeechLine{2, 0x3B, 0x3B, "no_jewellery"},
    SpeechLine{2, 0x48, 0x48, "no_material"},
    SpeechLine{2, 0x3C, 0x3C, "wish_tavern"},
    SpeechLine{2, 0x3D, 0x3D, "wish_church"},
    SpeechLine{2, 0x3E, 0x3E, "wish_school"},
    SpeechLine{2, 0x3F, 0x3F, "wish_college"},
    SpeechLine{2, 0x40, 0x40, "wish_doctor"},
    SpeechLine{2, 0x41, 0x41, "wish_baths"},
    SpeechLine{2, 0x42, 0x42, "wish_theatre"},
    SpeechLine{2, 0x43, 0x43, "cathedral"},
    SpeechLine{2, 0x44, 0x44, "palace"},
    SpeechLine{3, 0x0E, 0x0E, "rival_city"},
    SpeechLine{3, 0x0B, 0x0B, "rival_ship"},
    SpeechLine{3, 0x1F, 0x29, "rival_inhabitants"},
    SpeechLine{3, 0x49, 0x4B, "rival_answer"},
    SpeechLine{3, 0x59, 0x59, "player_left"},
    SpeechLine{3, 0x5A, 0x5A, "rival_defeated"},
    SpeechLine{5, 0x05, 0x05, "pirate_attack"},
    SpeechLine{5, 0x08, 0x08, "ship_attacked"},
    SpeechLine{5, 0x09, 0x09, "ship_sunk"},
    SpeechLine{5, 0x0F, 0x0F, "town_attacked"},
    SpeechLine{5, 0x10, 0x10, "landing"},
    SpeechLine{6, 0x06, 0x06, "ship_built"},
    SpeechLine{6, 0x07, 0x07, "ship_repaired"},
    SpeechLine{6, 0x0C, 0x0C, "soldier_trained"},
    SpeechLine{6, 0x0D, 0x0D, "soldiers_healed"},
    SpeechLine{6, 0x45, 0x46, "army_full"},
    SpeechLine{6, 0x47, 0x47, "fleet_full"},
    SpeechLine{7, 0x4D, 0x4D, "peace_broken"},
    SpeechLine{7, 0x4E, 0x4E, "peace_offered"},
    SpeechLine{7, 0x50, 0x50, "trade_ended"},
    SpeechLine{7, 0x51, 0x51, "trade_offered"},
});

struct AudioSettings {
    bool music = true;
    bool effects = true;
    bool random_music = true;
    std::int32_t music_volume = -1000;  ///< 1/100 dB
    std::int32_t effect_volume = 0;
    /// Voice messages per kind (Text.cod [SPEECHKIND]): [0] all, [1..7] Ereignisse .. Diplomatie,
    /// [8] Open1602's trade routes (kSpeechRoutes).
    std::array<bool, kMessageKinds> speech{true, true, true, true, true, true, true, true, true};
    /// Open1602: the lines (kSpeechLines) switched off one by one; their kind stays on.
    std::bitset<kSpeechLines.size()> muted_lines;
    /// Videos of the messages per kind, the same kinds ("Video: k, TRUE" in Game.dat switches off).
    std::array<bool, kMessageKinds> video{true, true, true, true, true, true, true, true, true};
    std::vector<std::string> disabled_songs;  ///< by track title (the original keeps indices)
};

/// Whether a message of `kind` is switched off completely: Open1602's own kinds (kSpeechRoutes on)
/// mute the whole message, its sound and its icon, where the original's kinds only swap the voice
/// for the message sound.
[[nodiscard]] constexpr bool message_muted(const AudioSettings& settings, std::uint8_t kind) noexcept {
    return kind >= kSpeechRoutes && kind < settings.speech.size() && !settings.speech[kind];
}

/// How much of a kind is spoken.
enum class SpeechState : std::uint8_t { Off, Partly, On };
[[nodiscard]] SpeechState speech_state(const AudioSettings& settings, std::uint8_t kind) noexcept;
/// Whether a line is spoken (the master switch aside).
[[nodiscard]] bool line_on(const AudioSettings& settings, std::size_t line) noexcept;
/// Whether message `message` (MELDUNG number) is switched off by its own line: it stays silent,
/// without the message sound, and keeps its text and icon.
[[nodiscard]] bool line_muted(const AudioSettings& settings, std::uint32_t message) noexcept;
/// A click on a kind: all of it off when it is all on, else all of it on.
void toggle_kind(AudioSettings& settings, std::uint8_t kind) noexcept;
/// A click on a line. In a kind switched off, it becomes the only line spoken.
void toggle_line(AudioSettings& settings, std::size_t line) noexcept;

/// The audio lines of the original's Game.dat (read only; Open1602 never writes it): Musik,
/// Samples, Random, Volume (the third value is the mission progress), Song, Speach, Video.
[[nodiscard]] AudioSettings parse_audio_settings(std::string_view game_dat);

/// Effects at places on the screen, as the original plays them: the place is the offset from
/// the middle of the view, -1 .. 1 across its width and height. Outside the view a sound is not
/// played (the original culls by the whole screen around the view's middle, U-015); inside it
/// pans with x and softens towards the corners (DirectSound3D with the listener half a view behind
/// the screen and rolloff 2). At most `per_frame` requests per frame play, as in
/// the original (10, later ones are dropped).
/// How many times one sound plays at once by default: once, as in the History Edition.
inline constexpr std::size_t kSoundCopies = 1;

class Effects {
public:
    Effects(annokit::audio::Mixer& mixer, SoundBank& bank, std::size_t per_frame = 10)
        : m_mixer(&mixer), m_bank(&bank), m_limit(per_frame) {}

    void set_enabled(bool on) noexcept { m_enabled = on; }
    void set_volume(std::int32_t centibel) noexcept { m_gain = setting_gain(centibel); }
    /// The sounds of the packages by their numbers from assets::kFirstPackageSound
    /// (package_sounds.hpp); nullptr for one that could not be decoded.
    void set_package_sounds(std::vector<std::shared_ptr<const annokit::audio::Pcm>> sounds) {
        m_package = std::move(sounds);
    }
    /// Sounds of packages in place of the original's, by the original's numbers (sounds.toml
    /// `replaces`); nullptr where the original's plays.
    void set_replaced_sounds(std::vector<std::shared_ptr<const annokit::audio::Pcm>> by_id) {
        m_replaced = std::move(by_id);
    }
    /// Queues a sound at (x, y) of the view: one of the original's, or of a package.
    void request(SampleId id, float x, float y);
    /// Plays what was queued since the last call. A sound already playing `copies` times is
    /// dropped, not restarted (set_copies).
    void flush();
    /// How many times one sound may play at once. The History Edition plays each sound once: a
    /// request while it still plays is dropped, so a wood full of birds never sounds more than its
    /// six calls at a time (the King's Edition allowed five of each).
    void set_copies(std::size_t copies) noexcept { m_copies = copies; }
    [[nodiscard]] std::size_t copies() const noexcept { return m_copies; }

    /// Volume and pan of a sound at (x, y) of the view; nothing outside it.
    [[nodiscard]] static std::optional<std::pair<float, float>> placement(float x, float y) noexcept;

private:
    struct Request {
        SampleId id = 0;
        float x = 0.0F;
        float y = 0.0F;
    };
    annokit::audio::Mixer* m_mixer;
    SoundBank* m_bank;
    std::size_t m_limit;
    std::size_t m_copies = kSoundCopies;
    bool m_enabled = true;
    float m_gain = 1.0F;
    std::vector<Request> m_queue;
    /// The voices each sound plays on; finished ones are let go when the sound is asked for again.
    std::map<const annokit::audio::Pcm*, std::vector<annokit::audio::Mixer::VoiceId>> m_playing;
    std::vector<std::shared_ptr<const annokit::audio::Pcm>> m_package;
    std::vector<std::shared_ptr<const annokit::audio::Pcm>> m_replaced;
};

/// The original's game view at 1024 x 768 (768 x 734 pixels): it hears its scenery (birds and
/// surf) only there, at each of its zoom levels (one, two and four pixels of the large level per
/// screen pixel).
inline constexpr double kOriginalViewWidth = 768.0;
inline constexpr double kOriginalViewHeight = 734.0;
/// The original's closest and farthest zoom: screen pixels per pixel of the large level.
inline constexpr double kOriginalNearMagnification = 1.0;
inline constexpr double kOriginalFarMagnification = 0.25;
/// The widest view the original hears its scenery in: its game view at the small zoom level, in
/// pixels of the large level (four each).
inline constexpr double kWidestViewWidth = kOriginalViewWidth / kOriginalFarMagnification;
inline constexpr double kWidestViewHeight = kOriginalViewHeight / kOriginalFarMagnification;

/// How far the scenery is heard, in view half sizes: the whole view up to the part of the world
/// the original's game view shows at the same magnification, beyond that (a larger screen or the
/// free zoom shows more) only the middle that view covers. A wood fills a large screen with many
/// more trees than the original's view, and every 25th of them calls; so more trees on screen
/// never sound more often than in the original at that zoom.
struct SceneryReach {
    float x = 1.0F;
    float y = 1.0F;
};
/// The reach for a view of `width` x `height` pixels of the large zoom level, shown at
/// `magnification` screen pixels per pixel of the large level. The original's view at that
/// magnification (between its closest and farthest zoom) is 768 x 734 screen pixels.
[[nodiscard]] SceneryReach scenery_reach(double width, double height, double magnification) noexcept;
/// Where a scenery sound at (x, y) of the view (Effects::request) plays: within the reach it is
/// placed as in the original's view, so it pans and softens as there; nothing outside.
[[nodiscard]] std::optional<std::pair<float, float>> scenery_place(const SceneryReach& reach, float x,
                                                                   float y) noexcept;

// ---- Voice messages ------------------------------------------------------------------------------

/// What a message (MELDUNG number) brings: its kind of voice message, the first
/// voice file and how many there are (every second number), the videos and flags.
struct MessageAudio {
    std::uint8_t kind = 0;  ///< [SPEECHKIND], 0 = only the master switch
    std::uint16_t base = 0;
    std::uint8_t voices = 0;
    std::uint8_t videos = 0;
    std::uint16_t flags = 0;
};
inline constexpr std::uint16_t kMessageVideoAlways = 0x01;     ///< video also when the place is on screen
inline constexpr std::uint16_t kMessageVideoQuarter = 0x08;    ///< on screen: video at a quarter of the times
inline constexpr std::uint16_t kMessageNormalSpeed = 0x02;     ///< the game falls back to normal speed
inline constexpr std::uint16_t kMessageVoiceHidden = 0x20;     ///< voice only if the place is off screen
inline constexpr std::uint16_t kMessageMultiplayerWin = 0x6B;  ///< + banner 0..3

[[nodiscard]] const MessageAudio* message_audio(std::uint16_t message) noexcept;

/// What a message plays, in general: an original message (from its MessageAudio) or one of
/// Open1602's own or a mod's (app::MessageTable), which may bring its own sound and pick its voices
/// and videos apart (the original takes both from `base`).
struct MessagePlayback {
    std::uint8_t kind = 0;  ///< [SPEECHKIND], 0 = only the master switch
    std::uint16_t flags = 0;
    std::uint16_t voice_base = 0;  ///< Speech8 files voice_base, voice_base + 2, ...
    std::uint8_t voices = 0;
    std::uint16_t video_base = 0;  ///< VideoSmk numbers video_base, video_base + 1, ...
    std::uint8_t videos = 0;
    std::shared_ptr<const annokit::audio::Pcm> sound;  ///< own sound, spoken instead of the Speech8 voices

    /// The playback of an original message.
    [[nodiscard]] static MessagePlayback of(const MessageAudio& m) {
        return MessagePlayback{m.kind, m.flags, m.base, m.voices, m.base, m.videos, nullptr};
    }
};

/// The voice of the messages (Speech8): four waiting at most, one speaking at a time, never cut
/// off. A message that finds no room, or has no voice, sounds event.wav.
class Voices {
public:
    Voices(annokit::audio::Mixer& mixer, SoundBank& bank, Effects& effects, std::uint32_t seed = 1602)
        : m_mixer(&mixer), m_bank(&bank), m_effects(&effects), m_random(seed) {}

    void set_settings(const AudioSettings& s) noexcept { m_settings = s; }
    /// Whether the video of a number can be played (the file exists, videos are wanted). Without
    /// it no message picks a video; a message whose video is missing speaks instead (the original
    /// stays silent then, U-024).
    void set_video_check(std::function<bool(std::uint16_t)> check) { m_video_check = std::move(check); }
    /// A message for the local player; `visible` whether its place is on screen. Returns the
    /// message's flags (kMessageNormalSpeed asks the game to slow down). A message plays its video
    /// instead of a voice when videos of its kind are on and its place is off screen, or always
    /// (flag 0x01), or at a quarter of the times (flag 0x08).
    std::uint16_t message(std::uint16_t message, bool visible);
    /// The same for a message described by its playback (own sound before the Speech8 voices).
    /// `muted`: neither voice nor message sound (line_muted()); its video follows the video options.
    std::uint16_t message(const MessagePlayback& m, bool visible, bool muted = false);
    /// One of `count` voice files base, base + 2, ... at random, without a message (the menu's
    /// "Wählt Euer Banner":). False if muted or no room.
    bool speak(std::uint16_t base, std::uint8_t count);
    /// The video the last messages asked for (the latest wins), once.
    [[nodiscard]] std::optional<std::uint16_t> take_video() noexcept { return std::exchange(m_video, std::nullopt); }
    /// Starts the next voice when the last one has ended; its file is read beside the game, so it
    /// speaks a moment later.
    void update() { next(false); }
    /// As update(), but waits for the file (tests).
    void finish_loading() { next(true); }
    void stop_all();
    [[nodiscard]] std::size_t waiting() const noexcept;
    [[nodiscard]] bool speaking() const noexcept { return m_mixer->playing(m_voice); }

private:
    static constexpr std::size_t kSlots = 4;
    /// A waiting voice: a Speech8 file number or a sound of its own.
    struct Slot {
        std::uint16_t number = 0;  ///< 0 and no sound: free
        std::shared_ptr<const annokit::audio::Pcm> sound;
        [[nodiscard]] bool free() const noexcept { return number == 0 && !sound; }
    };
    /// One of `count` files from `base` (every second number) into a free slot.
    bool queue(std::uint16_t base, std::uint8_t count);
    /// An own sound into a free slot.
    bool queue(std::shared_ptr<const annokit::audio::Pcm> sound);
    void next(bool wait);
    void play(std::shared_ptr<const annokit::audio::Pcm> pcm);
    annokit::audio::Mixer* m_mixer;
    SoundBank* m_bank;
    Effects* m_effects;
    std::mt19937 m_random;
    AudioSettings m_settings;
    std::function<bool(std::uint16_t)> m_video_check;
    std::optional<std::uint16_t> m_video;
    std::array<Slot, kSlots> m_queue{};
    std::size_t m_cursor = 0;
    annokit::audio::Mixer::VoiceId m_voice = annokit::audio::Mixer::kNoVoice;
    SoundLoader m_loader;
    std::shared_ptr<SoundLoader::Job> m_loading;  ///< the next voice, on its way
};

inline constexpr std::uint16_t kMessageRepeatVoice = 0x10;    ///< a repeat speaks again
inline constexpr std::uint16_t kMessageRepeatQuarter = 0x40;  ///< a repeat speaks again at a quarter of the times

/// The three newest messages, as the original keeps them, so that a message repeated over and over
/// (every cannon ball on the same ship) speaks and slows the game once:
/// - the same message about the same target only renews it; it speaks again only with
///   kMessageRepeatVoice (or kMessageRepeatQuarter, one in four);
/// - the same message within 10 tiles of a kept one is kept as well, without its voice;
/// - a fourth pushes out the oldest. The oldest goes 12 s of game time after it was last posted.
class MessageLog {
public:
    /// What a message is about: a ship (it moves), else its tile; neither: the player as a whole.
    struct Target {
        std::optional<std::uint32_t> ship;
        std::optional<std::pair<double, double>> tile;
        /// The same ship wherever it is now, else the same tile.
        friend bool operator==(const Target& a, const Target& b) noexcept {
            return a.ship || b.ship ? a.ship == b.ship : a.tile == b.tile;
        }
    };
    struct Post {
        bool voice = true;             ///< speaks (and may slow the game down)
        std::optional<Target> renews;  ///< the kept message it renewed, as it was
    };
    explicit MessageLog(std::uint32_t seed = 1602) : m_random(seed) {}
    /// A message `id` with its `flags` about `target` at game time `now_ms`.
    Post post(std::uint32_t id, std::uint16_t flags, const Target& target, std::uint64_t now_ms);
    void clear() noexcept { m_kept.clear(); }

private:
    struct Kept {
        std::uint32_t id = 0;
        Target target;
        std::uint64_t time_ms = 0;
    };
    std::vector<Kept> m_kept;  ///< oldest first
    std::mt19937 m_random;     ///< the interface's own, not the game's (S-112)
};

// ---- Music ---------------------------------------------------------------------------------------

/// The music: the tracks of MUSIC8 except Fight1..3, at random (not
/// one of the last few) or in order; battle music while shots fall near the middle of the view, back
/// 25 s after the last; a change fades out over 3 s. The order of the tracks is by name, not by
/// the file system's (U-014). The tracks of content packages come after the original's
/// (package_music.hpp).
class Music {
public:
    Music(annokit::audio::Mixer& mixer, SoundBank& bank, std::vector<std::string> tracks,
          std::vector<std::string> fights, std::uint32_t seed = 1602, std::vector<MusicTrack> own = {});

    /// Titles of the MUSIC8 files (without ".wav"), sorted: normal tracks and the Fight tracks.
    static void scan(const assets::GameDirectory& game, std::vector<std::string>& tracks,
                     std::vector<std::string>& fights);

    void set_settings(const AudioSettings& s);
    /// A shot at (x, y) of the view, in view half sizes; near the middle it calls the battle music.
    void shot(float x, float y, float view_width_px, float view_height_px, std::uint64_t game_ms);
    /// Every frame: `game_ms` the game time (the modes follow it), `real_ms` the frame time (fading).
    void update(std::uint64_t game_ms, std::uint32_t real_ms);

    [[nodiscard]] const std::vector<std::string>& tracks() const noexcept { return m_tracks; }
    /// Stops the track at once (a video starts); the next update picks a new one.
    void stop();
    /// Plays `title` now (a click on it in the list); the list goes on from there.
    void play(const std::string& title);
    /// Title playing now, empty if none (also while its file is still being decoded).
    [[nodiscard]] std::string playing() const;
    /// Waits for a track being decoded and starts it (tests; update() does so once it is there).
    void finish_loading();
    [[nodiscard]] bool battle() const noexcept { return m_battle; }

private:
    /// Starts decoding a track beside the game (FB-13: a track of 20 MB took a frame or two).
    void start(const std::string& title);
    /// The track decoded, if it is there (`wait`: waits for it); plays it.
    void take_loaded(bool wait);
    void fade_out();
    [[nodiscard]] std::optional<std::string> pick(std::uint64_t game_ms);
    /// Whether the track's file could not be decoded once: it is not tried again.
    [[nodiscard]] bool broken(const std::string& title) const { return m_broken.contains(title); }

    annokit::audio::Mixer* m_mixer;
    SoundBank* m_bank;
    std::vector<std::string> m_tracks;
    std::vector<std::string> m_fights;
    std::vector<MusicTrack> m_own;  ///< the packages' tracks, played from their files
    /// MUSIC8 titles a package's track plays in place of, with that track's file.
    std::map<std::string, std::filesystem::path> m_replaced;
    std::vector<bool> m_enabled;
    std::mt19937 m_random;
    AudioSettings m_settings;
    annokit::audio::Mixer::VoiceId m_voice = annokit::audio::Mixer::kNoVoice;
    std::string m_title;
    std::vector<std::string> m_history;  ///< last tracks played, newest last
    /// Tracks whose file could not be decoded: passed over from then on, so that a broken file is
    /// not read again and again (a list of only broken tracks would else retry it every frame).
    std::set<std::string> m_broken;
    std::optional<std::size_t> m_current;
    bool m_battle = false;
    std::uint64_t m_mode_ms = 0;  ///< game time of the last shot or mode change
    bool m_fading = false;
    std::uint32_t m_fade_ms = 0;
    SoundLoader m_loader;
    /// The track whose file is decoded. Dropped when the music stops.
    struct Loading {
        std::string title;
        std::shared_ptr<SoundLoader::Job> pcm;
    };
    std::optional<Loading> m_loading;
};

}  // namespace o1602::audio
