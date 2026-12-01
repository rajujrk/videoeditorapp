#include "capture/CaptureRecorder.h"

#include "encode/MediaWriter.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

namespace tve {

CaptureRecorder::CaptureRecorder(std::unique_ptr<CaptureSource> source, int frameRate)
    : m_source(std::move(source)), m_rate(std::max(1, frameRate)) {}

CaptureRecorder::~CaptureRecorder()
{
    if (m_recording)
        stop();
    std::lock_guard lock(m_mutex);
    releasePixelBuffer(m_latest);
    m_latest = nullptr;
}

bool CaptureRecorder::start(const std::string& path, std::string* error)
{
    if (m_recording || !m_source)
        return false;
    m_path = path;
    m_framesWritten = 0;
    m_failed = false;
    m_error.clear();
    m_paused = false;

    CaptureCallbacks cb;
    cb.frame = [this](PixelBufferRef buf, Ticks) {
        if (!buf || m_paused)
            return;
        std::lock_guard lock(m_mutex);
        retainPixelBuffer(buf);
        releasePixelBuffer(m_latest);
        m_latest = buf;
    };
    cb.sound = [this](const float* samples, int count) {
        if (!samples || count <= 0 || m_paused)
            return;
        std::lock_guard lock(m_mutex);
        m_sound.insert(m_sound.end(), samples, samples + std::size_t(count) * 2);
    };

    if (!m_source->start(std::move(cb), error))
        return false;
    {
        std::lock_guard lock(m_mutex);
        m_begin = std::chrono::steady_clock::now();
    }
    m_recording = true;
    m_writer = std::thread([this] { writerLoop(); });
    return true;
}

Ticks CaptureRecorder::elapsed() const
{
    if (!m_recording)
        return 0;
    std::lock_guard lock(m_mutex);
    const auto now = m_paused ? m_pausedAt : std::chrono::steady_clock::now();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now - m_begin).count();
    return std::max<Ticks>(0, Ticks(double(ns) * double(kTicksPerSecond) / 1e9));
}

void CaptureRecorder::pause()
{
    if (!m_recording || m_paused)
        return;
    std::lock_guard lock(m_mutex);
    m_paused = true;
    m_pausedAt = std::chrono::steady_clock::now();
}

void CaptureRecorder::resume()
{
    if (!m_recording || !m_paused)
        return;
    std::lock_guard lock(m_mutex);
    const auto pausedFor = std::chrono::steady_clock::now() - m_pausedAt;
    m_begin += pausedFor;
    m_paused = false;
}

std::optional<CaptureRecorder::Take> CaptureRecorder::stop(std::string* error)
{
    if (!m_recording)
        return std::nullopt;
    m_recording = false;
    m_source->stop();
    if (m_writer.joinable())
        m_writer.join();
    {
        std::lock_guard lock(m_mutex);
        releasePixelBuffer(m_latest);
        m_latest = nullptr;
        m_sound.clear();
    }
    if (m_failed) {
        if (error) *error = m_error;
        return std::nullopt;
    }
    Take take;
    take.path = m_path;
    take.duration = Ticks(m_framesWritten) * kTicksPerSecond / m_rate;
    take.width = m_source->width();
    take.height = m_source->height();
    take.hasSound = m_source->hasSound();
    return take;
}

void CaptureRecorder::writerLoop()
{
    MediaSettings settings;
    settings.width = std::max(2, m_source->width() & ~1);
    settings.height = std::max(2, m_source->height() & ~1);
    settings.frameRate = FrameRate{m_rate, 1};
    settings.codec = VideoCodec::H264;
    settings.audio = m_source->hasSound();
    std::string openErr;
    auto writer = MediaWriter::open(m_path, settings, &openErr);
    if (!writer) {
        m_failed = true;
        m_error = openErr;
        return;
    }

    const auto period = std::chrono::microseconds(1'000'000 / m_rate);
    while (m_recording) {
        const auto t0 = std::chrono::steady_clock::now();
        if (!m_paused) {
            PixelBufferRef frame = nullptr;
            std::vector<float> audio;
            {
                std::lock_guard lock(m_mutex);
                if (m_latest) {
                    frame = m_latest;
                    retainPixelBuffer(frame);
                }
                audio.swap(m_sound);
            }
            if (frame) {
                if (!frame->isBgra() && !frame->isTenBit()) {
                    if (!writer->writeVideo(frame->plane0.data(), int(frame->stride0),
                                            frame->plane1.data(), int(frame->stride1))) {
                        m_failed = true;
                        m_error = writer->lastError();
                        releasePixelBuffer(frame);
                        break;
                    }
                    ++m_framesWritten;
                }
                releasePixelBuffer(frame);
            }
            if (!audio.empty() && settings.audio)
                writer->writeAudio(audio.data(), int(audio.size() / 2));
        }
        std::this_thread::sleep_until(t0 + period);
    }
    if (!m_failed && !writer->finish()) {
        m_failed = true;
        m_error = writer->lastError();
    }
}

CursorLog::CursorLog(std::array<double, 4> area, bool test) : m_area(area), m_test(test) {}
CursorLog::~CursorLog()
{
    if (m_running)
        stop();
}

void CursorLog::start()
{
    if (m_running)
        return;
    m_log = {};
    m_paused = false;
    m_running = true;
    m_thread = std::thread([this] { run(); });
}

void CursorLog::pause() { m_paused = true; }
void CursorLog::resume() { m_paused = false; }

CursorEffects CursorLog::stop()
{
    m_running = false;
    if (m_thread.joinable())
        m_thread.join();
    return m_log;
}

void CursorLog::run()
{
    const auto period = std::chrono::milliseconds(16);
    Ticks t = 0;
    bool wasDown = false;
    while (m_running) {
        const auto t0 = std::chrono::steady_clock::now();
        if (!m_paused) {
            double x = 0.5;
            double y = 0.5;
            bool down = false;
            if (m_test) {
                const double sec = toSeconds(t);
                x = 0.5 + 0.25 * std::cos(sec * 2.0 * std::numbers::pi * 0.5);
                y = 0.5 + 0.25 * std::sin(sec * 2.0 * std::numbers::pi * 0.5);
                down = (int(sec * 10) % 10) == 0;
            } else {
#ifdef _WIN32
                POINT pt{};
                if (GetCursorPos(&pt) && m_area[2] > 0 && m_area[3] > 0) {
                    x = std::clamp((double(pt.x) - m_area[0]) / m_area[2], 0.0, 1.0);
                    y = std::clamp((double(pt.y) - m_area[1]) / m_area[3], 0.0, 1.0);
                }
                down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
#endif
            }
            m_log.moves.push_back({t, x, y});
            if (down && !wasDown)
                m_log.clicks.push_back({t, x, y});
            wasDown = down;
            t += kTicksPerSecond / 60;
        }
        std::this_thread::sleep_until(t0 + period);
    }
}

} // namespace tve
