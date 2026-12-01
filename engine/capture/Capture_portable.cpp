#include "capture/Capture.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>

namespace tve {

namespace {

class TestCaptureSource final : public CaptureSource {
public:
    TestCaptureSource(int width, int height, int frameRate, bool sound)
        : m_width(width & ~1), m_height(height & ~1), m_rate(std::max(1, frameRate)), m_sound(sound) {}
    ~TestCaptureSource() override { stop(); }

    bool start(CaptureCallbacks callbacks, std::string*) override
    {
        stop();
        m_callbacks = std::move(callbacks);
        m_running = true;
        m_thread = std::thread([this] { run(); });
        return true;
    }

    void stop() override
    {
        m_running = false;
        if (m_thread.joinable())
            m_thread.join();
    }

    int width() const override { return m_width; }
    int height() const override { return m_height; }
    bool hasSound() const override { return m_sound; }

private:
    void run()
    {
        const auto period = std::chrono::microseconds(1'000'000 / m_rate);
        const int samplesPerFrame = 48000 / m_rate;
        std::vector<float> audio(std::size_t(samplesPerFrame) * 2);
        std::int64_t frameIndex = 0;
        double phase = 0.0;
        const double step = 2.0 * std::numbers::pi * 440.0 / 48000.0;

        while (m_running) {
            const auto t0 = std::chrono::steady_clock::now();
            if (m_callbacks.frame) {
                PixelBufferRef buf = createPixelBuffer(m_width, m_height, PixelFormat::NV12);
                if (buf) {
                    const std::uint8_t luma = std::uint8_t(32 + ((frameIndex * 7) % 180));
                    std::fill(buf->plane0.begin(), buf->plane0.end(), luma);
                    std::fill(buf->plane1.begin(), buf->plane1.end(), std::uint8_t(128));
                    const Ticks pts = Ticks(frameIndex) * kTicksPerSecond / m_rate;
                    m_callbacks.frame(buf, pts);
                    releasePixelBuffer(buf);
                }
            }
            if (m_sound && m_callbacks.sound) {
                for (int i = 0; i < samplesPerFrame; ++i) {
                    const float s = float(std::sin(phase) * 0.2);
                    phase += step;
                    audio[std::size_t(i * 2)] = s;
                    audio[std::size_t(i * 2 + 1)] = s;
                }
                m_callbacks.sound(audio.data(), samplesPerFrame);
            }
            ++frameIndex;
            std::this_thread::sleep_until(t0 + period);
        }
    }

    int m_width;
    int m_height;
    int m_rate;
    bool m_sound;
    CaptureCallbacks m_callbacks;
    std::atomic<bool> m_running{false};
    std::thread m_thread;
};

class UnsupportedCaptureSource final : public CaptureSource {
public:
    explicit UnsupportedCaptureSource(std::string reason) : m_reason(std::move(reason)) {}
    bool start(CaptureCallbacks, std::string* error) override
    {
        if (error) *error = m_reason;
        return false;
    }
    void stop() override {}
    int width() const override { return 0; }
    int height() const override { return 0; }

private:
    std::string m_reason;
};

} // namespace

std::vector<ScreenTarget> screenTargets(std::string*) { return {}; }

std::unique_ptr<CaptureSource> makeScreenSource(const ScreenTarget&, std::optional<std::array<double, 4>>, bool, int,
                                                std::vector<std::uint32_t>)
{
    return std::make_unique<UnsupportedCaptureSource>(
        "Native screen capture is currently implemented for macOS ScreenCaptureKit");
}

std::vector<CameraDevice> cameras() { return {}; }

std::unique_ptr<CaptureSource> makeCameraSource(const std::string&, int)
{
    return std::make_unique<UnsupportedCaptureSource>(
        "Native camera capture is currently implemented for macOS AVFoundation");
}

std::unique_ptr<CaptureSource> makeTestSource(int width, int height, int frameRate, bool sound)
{
    return std::make_unique<TestCaptureSource>(width, height, frameRate, sound);
}

CaptureAccess screenAccess() { return CaptureAccess::Granted; }
void requestScreenAccess() {}
CaptureAccess cameraAccess() { return CaptureAccess::Granted; }
void requestCameraAccess(std::function<void(bool)> done)
{
    if (done) done(true);
}

} // namespace tve
