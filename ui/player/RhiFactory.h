#pragma once

#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

#include <memory>

namespace tve::rhi {

// Creates an offscreen QRhi on the native graphics backend for each platform:
// Metal on macOS, Direct3D 11 on Windows, and OpenGL ES / OpenGL on Linux.
inline std::unique_ptr<QRhi> createOffscreen()
{
#if defined(Q_OS_MACOS)
    QRhiMetalInitParams params;
    return std::unique_ptr<QRhi>(QRhi::create(QRhi::Metal, &params));
#elif defined(Q_OS_WIN)
    QRhiD3D11InitParams params;
    return std::unique_ptr<QRhi>(QRhi::create(QRhi::D3D11, &params));
#else
    QRhiGles2InitParams params;
    params.fallbackSurface = QRhiGles2InitParams::newFallbackSurface();
    return std::unique_ptr<QRhi>(QRhi::create(QRhi::OpenGLES2, &params));
#endif
}

} // namespace tve::rhi
