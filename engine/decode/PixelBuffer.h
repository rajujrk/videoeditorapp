#pragma once

#include "model/Colour.h"

#ifdef __APPLE__
#include <CoreVideo/CoreVideo.h>
#else
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>
#endif

namespace tve {

#ifdef __APPLE__

using PixelBufferRef = CVPixelBufferRef;

inline PixelBufferRef retainPixelBuffer(PixelBufferRef buffer)
{
    if (buffer)
        CVPixelBufferRetain(buffer);
    return buffer;
}

inline void releasePixelBuffer(PixelBufferRef buffer)
{
    if (buffer)
        CVPixelBufferRelease(buffer);
}

#else

enum class PixelFormat {
    NV12,
    NV12Full,
    P010,
    P010Full,
    BGRA,
};

// Portable reference-counted CPU pixel buffer for Windows and Linux.
// Holds NV12 / P010 bi-planar YUV or 32-bit BGRA frames so the decoder,
// thumbnailer, proxy maker, analyzer, and Qt RHI compositor share one type.
struct PixelBuffer {
    std::atomic<int> refCount{1};
    int width = 0;
    int height = 0;
    PixelFormat format = PixelFormat::NV12;
    ColourSpace colour{};
    bool bt2020 = false;
    std::vector<std::uint8_t> plane0;
    std::vector<std::uint8_t> plane1;
    std::size_t stride0 = 0;
    std::size_t stride1 = 0;
    int chromaWidth = 0;
    int chromaHeight = 0;

    bool isTenBit() const
    {
        return format == PixelFormat::P010 || format == PixelFormat::P010Full;
    }
    bool isFullRange() const
    {
        return format == PixelFormat::NV12Full || format == PixelFormat::P010Full;
    }
    bool isBgra() const { return format == PixelFormat::BGRA; }
};

using PixelBufferRef = PixelBuffer*;

inline PixelBufferRef createPixelBuffer(int width, int height, PixelFormat format)
{
    if (width <= 0 || height <= 0)
        return nullptr;
    auto* buf = new PixelBuffer();
    buf->width = width;
    buf->height = height;
    buf->format = format;
    if (format == PixelFormat::BGRA) {
        buf->stride0 = std::size_t(width) * 4;
        buf->plane0.resize(buf->stride0 * std::size_t(height));
    } else if (format == PixelFormat::P010 || format == PixelFormat::P010Full) {
        buf->stride0 = std::size_t(width) * 2;
        buf->chromaWidth = (width + 1) / 2;
        buf->chromaHeight = (height + 1) / 2;
        buf->stride1 = std::size_t(buf->chromaWidth) * 4;
        buf->plane0.resize(buf->stride0 * std::size_t(height));
        buf->plane1.resize(buf->stride1 * std::size_t(buf->chromaHeight));
    } else {
        buf->stride0 = std::size_t(width);
        buf->chromaWidth = (width + 1) / 2;
        buf->chromaHeight = (height + 1) / 2;
        buf->stride1 = std::size_t(buf->chromaWidth) * 2;
        buf->plane0.resize(buf->stride0 * std::size_t(height));
        buf->plane1.resize(buf->stride1 * std::size_t(buf->chromaHeight));
    }
    return buf;
}

inline PixelBufferRef retainPixelBuffer(PixelBufferRef buffer)
{
    if (buffer)
        buffer->refCount.fetch_add(1, std::memory_order_relaxed);
    return buffer;
}

inline void releasePixelBuffer(PixelBufferRef buffer)
{
    if (buffer && buffer->refCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
        delete buffer;
}

#endif

} // namespace tve
