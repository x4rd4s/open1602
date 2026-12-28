// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reads, decodes or makes sounds beside the game, one after the other on a thread of its own: a
// frame never waits for a file or a decoder.
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

#include "annokit/audio/wav.hpp"
#include "annokit/core/result.hpp"

namespace o1602::audio {

class SoundLoader {
public:
    using Decode = std::function<annokit::core::Result<annokit::audio::Pcm>()>;

    /// A sound on its way. Let go of before its turn it is never decoded.
    class Job {
    public:
        [[nodiscard]] bool ready() const {
            return m_pcm.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        }
        /// The sound, once; waits for it if it is not ready().
        [[nodiscard]] annokit::core::Result<annokit::audio::Pcm> take() { return m_pcm.get(); }

    private:
        friend class SoundLoader;
        void run();
        Decode m_decode;
        std::promise<annokit::core::Result<annokit::audio::Pcm>> m_done;
        std::future<annokit::core::Result<annokit::audio::Pcm>> m_pcm = m_done.get_future();
    };

    SoundLoader() = default;
    SoundLoader(const SoundLoader&) = delete;
    SoundLoader& operator=(const SoundLoader&) = delete;
    /// Waits for the sound being decoded; those behind it are not begun.
    ~SoundLoader();

    /// `decode` runs on the loader's thread: what it uses must outlive the loader.
    [[nodiscard]] std::shared_ptr<Job> start(Decode decode);

private:
    void work();

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::weak_ptr<Job>> m_waiting;  ///< guarded by m_mutex
    bool m_stop = false;                       ///< guarded by m_mutex
    std::thread m_thread;
};

}  // namespace o1602::audio
