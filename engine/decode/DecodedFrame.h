#pragma once

#include "decode/PixelBuffer.h"
#include "model/Time.h"

#include <utility>

namespace tve {

// A decoded picture held as an IOSurface-backed CVPixelBuffer on macOS (zero-copy to Metal)
// or a reference-counted PixelBuffer on Windows and Linux (uploaded to Qt RHI textures).
// Owns one retain on the buffer; a copy is another retain on the same buffer (see share()).
class DecodedFrame {
public:
    DecodedFrame() = default;
    DecodedFrame(PixelBufferRef buffer, Ticks pts) : m_buffer(buffer), m_pts(pts) {}
    ~DecodedFrame() { reset(); }

    DecodedFrame(DecodedFrame&& other) noexcept
        : m_buffer(std::exchange(other.m_buffer, nullptr)), m_pts(other.m_pts) {}
    DecodedFrame& operator=(DecodedFrame&& other) noexcept
    {
        if (this != &other) {
            reset();
            m_buffer = std::exchange(other.m_buffer, nullptr);
            m_pts = other.m_pts;
        }
        return *this;
    }
    DecodedFrame(const DecodedFrame& other) : m_buffer(other.m_buffer), m_pts(other.m_pts)
    {
        retainPixelBuffer(m_buffer);
    }
    DecodedFrame& operator=(const DecodedFrame& other)
    {
        if (this != &other) {
            retainPixelBuffer(other.m_buffer);
            reset();
            m_buffer = other.m_buffer;
            m_pts = other.m_pts;
        }
        return *this;
    }

    // Another reference to the same pixel buffer (no copy), e.g. to show one decoded
    // picture in several composite frames.
    DecodedFrame share() const
    {
        retainPixelBuffer(m_buffer);
        return DecodedFrame(m_buffer, m_pts);
    }

    PixelBufferRef pixelBuffer() const { return m_buffer; }
    Ticks pts() const { return m_pts; }
    void setPts(Ticks pts) { m_pts = pts; }
    explicit operator bool() const { return m_buffer != nullptr; }

    void reset()
    {
        releasePixelBuffer(m_buffer);
        m_buffer = nullptr;
    }

private:
    PixelBufferRef m_buffer = nullptr;
    Ticks m_pts = 0;
};

} // namespace tve
