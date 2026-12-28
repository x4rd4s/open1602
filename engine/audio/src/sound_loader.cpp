// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/audio/sound_loader.hpp"

#include <exception>
#include <system_error>
#include <utility>

namespace o1602::audio {

void SoundLoader::Job::run() {
    annokit::core::Result<annokit::audio::Pcm> pcm =
        annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not enough memory");
    try {
        pcm = m_decode();
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch)
        // As a sound that cannot be played.
    }
    m_done.set_value(std::move(pcm));
}

SoundLoader::~SoundLoader() {
    {
        const std::scoped_lock lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_one();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

std::shared_ptr<SoundLoader::Job> SoundLoader::start(Decode decode) {
    auto job = std::make_shared<Job>();
    job->m_decode = std::move(decode);
    if (!m_thread.joinable()) {
        try {
            m_thread = std::thread([this] { work(); });
        } catch (const std::system_error&) {
            job->run();  // no thread to be had: here and now
            return job;
        }
    }
    {
        const std::scoped_lock lock(m_mutex);
        m_waiting.push_back(job);
    }
    m_wake.notify_one();
    return job;
}

void SoundLoader::work() {
    std::unique_lock lock(m_mutex);
    for (;;) {
        m_wake.wait(lock, [this] { return m_stop || !m_waiting.empty(); });
        if (m_stop) {
            return;
        }
        const std::shared_ptr<Job> job = m_waiting.front().lock();
        m_waiting.pop_front();
        if (job) {
            lock.unlock();
            job->run();
            lock.lock();
        }
    }
}

}  // namespace o1602::audio
