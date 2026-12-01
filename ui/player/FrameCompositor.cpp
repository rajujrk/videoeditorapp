#include "FrameCompositor.h"

#include "StillImage.h"
#include "Stickers.h"
#include "DrawingRenderer.h"
#include "TitleRenderer.h"
#include "VideoView.h"

#include "gpu/ColorGrader.h"
#include "gpu/ColourPass.h"
#include "gpu/SpherePass.h"
#include "decode/ColourTags.h"
#include "gpu/Compositor.h"
#include "gpu/MaskRenderer.h"
#include "gpu/EffectChain.h"
#include "gpu/LayerPlacement.h"
#include "gpu/TransitionRenderer.h"
#include "analysis/DepthVision.h"
#include "analysis/PeopleVision.h"

#include <QColorSpace>
#include <QFile>
#include <QMatrix4x4>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

#ifdef __APPLE__
#import <CoreVideo/CVMetalTextureCache.h>
#import <Metal/Metal.h>
#endif

#include <set>

namespace {

QShader loadShader(const QString& name)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("VideoView: missing shader %s", qPrintable(name));
        return {};
    }
    return QShader::fromSerialized(file.readAll());
}

struct PlaneFormats {
    bool supported = false;
    bool fullRange = false;
    bool rgba = false; // one BGRA plane: colour and transparency, no conversion
    QRhiTexture::Format luma = QRhiTexture::R8;
    QRhiTexture::Format chroma = QRhiTexture::RG8;
#ifdef __APPLE__
    MTLPixelFormat metalLuma = MTLPixelFormatR8Unorm;
    MTLPixelFormat metalChroma = MTLPixelFormatRG8Unorm;
#endif
};

#ifdef __APPLE__
PlaneFormats planeFormats(OSType pixelFormat)
{
    switch (pixelFormat) {
    case kCVPixelFormatType_32BGRA:
        return {.supported = true, .rgba = true, .luma = QRhiTexture::BGRA8, .chroma = QRhiTexture::BGRA8,
                .metalLuma = MTLPixelFormatBGRA8Unorm, .metalChroma = MTLPixelFormatBGRA8Unorm};
    // 4:2:0, 4:2:2 (ProRes 422) and 4:4:4: the chroma plane's size says which, and the
    // shader samples it by normalized coordinates either way.
    case kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange:
    case kCVPixelFormatType_422YpCbCr8BiPlanarVideoRange:
    case kCVPixelFormatType_444YpCbCr8BiPlanarVideoRange:
        return {.supported = true};
    case kCVPixelFormatType_420YpCbCr8BiPlanarFullRange:
    case kCVPixelFormatType_422YpCbCr8BiPlanarFullRange:
    case kCVPixelFormatType_444YpCbCr8BiPlanarFullRange:
        return {.supported = true, .fullRange = true};
    case kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange:
    case kCVPixelFormatType_420YpCbCr10BiPlanarFullRange:
    case kCVPixelFormatType_422YpCbCr10BiPlanarVideoRange:
    case kCVPixelFormatType_422YpCbCr10BiPlanarFullRange:
    case kCVPixelFormatType_444YpCbCr10BiPlanarVideoRange:
    case kCVPixelFormatType_444YpCbCr10BiPlanarFullRange:
    case kCVPixelFormatType_422YpCbCr16BiPlanarVideoRange:
    case kCVPixelFormatType_444YpCbCr16BiPlanarVideoRange:
        // 10-bit samples sit in the high bits of 16-bit words, so normalized values
        // match the 8-bit ones closely enough for the same matrix.
        return {.supported = true,
                .fullRange = pixelFormat == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange
                          || pixelFormat == kCVPixelFormatType_422YpCbCr10BiPlanarFullRange
                          || pixelFormat == kCVPixelFormatType_444YpCbCr10BiPlanarFullRange,
                .luma = QRhiTexture::R16,
                .chroma = QRhiTexture::RG16,
                .metalLuma = MTLPixelFormatR16Unorm,
                .metalChroma = MTLPixelFormatRG16Unorm};
    default:
        return {};
    }
}
#else
PlaneFormats planeFormats(tve::PixelFormat format)
{
    switch (format) {
    case tve::PixelFormat::BGRA:
        return {.supported = true, .rgba = true, .luma = QRhiTexture::BGRA8, .chroma = QRhiTexture::BGRA8};
    case tve::PixelFormat::NV12:
        return {.supported = true};
    case tve::PixelFormat::NV12Full:
        return {.supported = true, .fullRange = true};
    case tve::PixelFormat::P010:
        return {.supported = true, .luma = QRhiTexture::R16, .chroma = QRhiTexture::RG16};
    case tve::PixelFormat::P010Full:
        return {.supported = true, .fullRange = true, .luma = QRhiTexture::R16, .chroma = QRhiTexture::RG16};
    }
    return {};
}
#endif

// Maps normalized (Y, Cb, Cr, 1) samples to RGB, folding the range expansion in.
QMatrix4x4 yuvToRgbMatrix(tve::PixelBufferRef buffer, bool fullRange)
{
    double kr = 0.2126;
    double kb = 0.0722; // BT.709 unless the buffer says otherwise
#ifdef __APPLE__
    if (CFTypeRef matrix = CVBufferCopyAttachment(buffer, kCVImageBufferYCbCrMatrixKey, nullptr)) {
        if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_601_4)) {
            kr = 0.299;
            kb = 0.114;
        } else if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_2020)) {
            kr = 0.2627;
            kb = 0.0593;
        }
        CFRelease(matrix);
    }
#else
    if (buffer && buffer->bt2020) {
        kr = 0.2627;
        kb = 0.0593;
    } else if (buffer && buffer->height <= 576) {
        kr = 0.299;
        kb = 0.114;
    }
#endif
    const double kg = 1.0 - kr - kb;

    const double ys = fullRange ? 1.0 : 255.0 / 219.0;
    const double yo = fullRange ? 0.0 : -16.0 / 219.0;
    const double cs = fullRange ? 1.0 : 255.0 / 224.0;
    const double co = fullRange ? -128.0 / 255.0 : -128.0 / 224.0;

    const double rCr = 2.0 * (1.0 - kr);
    const double bCb = 2.0 * (1.0 - kb);
    const double gCb = 2.0 * kb * (1.0 - kb) / kg;
    const double gCr = 2.0 * kr * (1.0 - kr) / kg;

    auto f = [](double v) { return static_cast<float>(v); };
    return QMatrix4x4(f(ys), 0.0f, f(rCr * cs), f(yo + rCr * co),
                      f(ys), f(-gCb * cs), f(-gCr * cs), f(yo - (gCb + gCr) * co),
                      f(ys), f(bCb * cs), 0.0f, f(yo + bCb * co),
                      0.0f, 0.0f, 0.0f, 1.0f);
}

tve::EffectInstance toInstance(const tve::ClipEffect& effect)
{
    return tve::EffectInstance{effect.effectId, effect.enabled, effect.values};
}

} // namespace

FrameCompositor::FrameCompositor(QRhi* rhi) : m_rhi(rhi)
{
    if (!m_rhi)
        return;
#ifdef __APPLE__
    if (m_rhi->backend() != QRhi::Metal) {
        qWarning("FrameCompositor: zero-copy video needs the Metal backend, got %s", m_rhi->backendName());
        return;
    }
    auto* handles = static_cast<const QRhiMetalNativeHandles*>(m_rhi->nativeHandles());
    CVMetalTextureCacheRef cache = nullptr;
    if (CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, (id<MTLDevice>)(void*)handles->dev, nullptr,
                                  &cache) != kCVReturnSuccess) {
        qWarning("FrameCompositor: cannot create CVMetalTextureCache");
        m_textureCache = nullptr;
        return;
    }
    m_textureCache = cache;
#endif
    m_videoVert = loadShader(QStringLiteral(":/shaders/video.vert.qsb"));
    m_videoFrag = loadShader(QStringLiteral(":/shaders/video.frag.qsb"));
    m_sampler.reset(m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                      QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    m_sampler->create();
    // The layer slots' YUV pipeline is built on first use, against their render pass.
    m_compositor = std::make_unique<tve::Compositor>(m_rhi);
    m_transitions = std::make_unique<tve::TransitionRenderer>(m_rhi, tve::EffectLibrary::builtIn());
    m_grader = std::make_unique<tve::ColorGrader>(m_rhi);
    m_colour = std::make_unique<tve::ColourPass>(m_rhi);
    m_sphere = std::make_unique<tve::SpherePass>(m_rhi);
    m_masks = std::make_unique<tve::MaskRenderer>(m_rhi);
}

FrameCompositor::~FrameCompositor()
{
#ifdef __APPLE__
    if (m_textureCache)
        CFRelease(m_textureCache);
#endif
}

void FrameCompositor::reset()
{
    m_clipChains.clear();
    m_canvasChains.clear();
    m_titles.clear();
    m_drawings.clear();
    m_stickers.clear();
    m_stills.clear();
    m_personMattes.clear();
    m_beautyMasks.clear();
    m_depthMaps.clear();
    m_denoise.clear();
}

void FrameCompositor::flushTextureCache()
{
#ifdef __APPLE__
    if (m_textureCache)
        CVMetalTextureCacheFlush(static_cast<CVMetalTextureCacheRef>(m_textureCache), 0);
#endif
}

FrameCompositor::LayerSlot& FrameCompositor::slot(std::size_t index)
{
    while (m_slots.size() <= index) {
        LayerSlot slot;
        slot.luma.reset(m_rhi->newTexture(QRhiTexture::R8, QSize(1, 1)));
        slot.luma->create();
        slot.chroma.reset(m_rhi->newTexture(QRhiTexture::RG8, QSize(1, 1)));
        slot.chroma->create();
        slot.uniforms.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 80));
        slot.uniforms->create();
        slot.bindings.reset(m_rhi->newShaderResourceBindings());
        slot.bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(
                0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                slot.uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, slot.luma.get(),
                                                      m_sampler.get()),
            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, slot.chroma.get(),
                                                      m_sampler.get()),
        });
        slot.bindings->create();
        m_slots.push_back(std::move(slot));
    }
    return m_slots[index];
}

QRhiTexture* FrameCompositor::convertLayer(QRhiCommandBuffer* cb, LayerSlot& slot, tve::PixelBufferRef buffer,
                                           std::vector<RetainedGpuTexture>& retained)
{
    if (!buffer)
        return nullptr;
#ifdef __APPLE__
    const PlaneFormats formats = planeFormats(CVPixelBufferGetPixelFormatType(buffer));
    if (!formats.supported)
        return nullptr;

    // A BGRA buffer has one plane; it stands in for both (the shader reads only the first).
    const size_t lumaWidth = formats.rgba ? CVPixelBufferGetWidth(buffer) : CVPixelBufferGetWidthOfPlane(buffer, 0);
    const size_t lumaHeight = formats.rgba ? CVPixelBufferGetHeight(buffer) : CVPixelBufferGetHeightOfPlane(buffer, 0);
    const size_t chromaWidth = formats.rgba ? lumaWidth : CVPixelBufferGetWidthOfPlane(buffer, 1);
    const size_t chromaHeight = formats.rgba ? lumaHeight : CVPixelBufferGetHeightOfPlane(buffer, 1);
    CVMetalTextureRef luma = nullptr;
    CVMetalTextureRef chroma = nullptr;
    auto cache = static_cast<CVMetalTextureCacheRef>(m_textureCache);
    if (CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, cache, buffer, nullptr,
                                                  formats.metalLuma, lumaWidth, lumaHeight, 0, &luma)
            != kCVReturnSuccess
        || CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, cache, buffer, nullptr,
                                                     formats.metalChroma, chromaWidth, chromaHeight,
                                                     formats.rgba ? 0 : 1, &chroma)
            != kCVReturnSuccess) {
        if (luma)
            CFRelease(luma);
        return nullptr;
    }
    retained.push_back(luma);
    retained.push_back(chroma);

    slot.luma->setFormat(formats.luma);
    slot.luma->setPixelSize(QSize(int(lumaWidth), int(lumaHeight)));
    slot.luma->createFrom({quint64(quintptr((void*)CVMetalTextureGetTexture(luma))), 0});
    slot.chroma->setFormat(formats.chroma);
    slot.chroma->setPixelSize(QSize(int(chromaWidth), int(chromaHeight)));
    slot.chroma->createFrom({quint64(quintptr((void*)CVMetalTextureGetTexture(chroma))), 0});

    const QSize size(int(CVPixelBufferGetWidth(buffer)), int(CVPixelBufferGetHeight(buffer)));
#else
    (void)retained;
    const PlaneFormats formats = planeFormats(buffer->format);
    if (!formats.supported)
        return nullptr;
    const QSize size(buffer->width, buffer->height);
    const QSize lumaSize(buffer->width, buffer->height);
    const QSize chromaSize = formats.rgba ? QSize(1, 1) : QSize(buffer->chromaWidth, buffer->chromaHeight);
    if (slot.luma->format() != formats.luma || slot.luma->pixelSize() != lumaSize) {
        slot.luma->setFormat(formats.luma);
        slot.luma->setPixelSize(lumaSize);
        if (!slot.luma->create())
            return nullptr;
    }
    if (slot.chroma->format() != formats.chroma || slot.chroma->pixelSize() != chromaSize) {
        slot.chroma->setFormat(formats.chroma);
        slot.chroma->setPixelSize(chromaSize);
        if (!slot.chroma->create())
            return nullptr;
    }
#endif
    if (!slot.rgb || slot.rgb->pixelSize() != size) {
        const QRhiTexture::Format format =
            m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8;
        slot.target.reset();
        // (A transfer source too: temporal denoise keeps a copy of the frame.)
        slot.rgb.reset(m_rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        if (!slot.rgb->create())
            return nullptr;
        slot.target.reset(m_rhi->newTextureRenderTarget({slot.rgb.get()}));
        if (!m_layerRenderPass)
            m_layerRenderPass.reset(slot.target->newCompatibleRenderPassDescriptor());
        slot.target->setRenderPassDescriptor(m_layerRenderPass.get());
        if (!slot.target->create())
            return nullptr;
    }
    if (!m_yuvPipeline) {
        m_yuvPipeline.reset(m_rhi->newGraphicsPipeline());
        m_yuvPipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
        m_yuvPipeline->setShaderStages({{QRhiShaderStage::Vertex, m_videoVert}, {QRhiShaderStage::Fragment, m_videoFrag}});
        m_yuvPipeline->setVertexInputLayout({});
        m_yuvPipeline->setShaderResourceBindings(slot.bindings.get());
        m_yuvPipeline->setRenderPassDescriptor(m_layerRenderPass.get());
        if (!m_yuvPipeline->create()) {
            m_yuvPipeline.reset();
            return nullptr;
        }
    }

    const QMatrix4x4 matrix = yuvToRgbMatrix(buffer, formats.fullRange);
    const float fullFrame[4] = {1.0f, 1.0f, m_rhi->isYUpInNDC() ? 1.0f : 0.0f, formats.rgba ? 1.0f : 0.0f};
    QRhiResourceUpdateBatch* updates = m_rhi->nextResourceUpdateBatch();
#ifndef __APPLE__
    {
        QRhiTextureSubresourceUploadDescription lumaDesc(buffer->plane0.data(), quint32(buffer->plane0.size()));
        lumaDesc.setDataStride(quint32(buffer->stride0));
        updates->uploadTexture(slot.luma.get(), QRhiTextureUploadDescription({0, 0, lumaDesc}));
        if (!formats.rgba && !buffer->plane1.empty()) {
            QRhiTextureSubresourceUploadDescription chromaDesc(buffer->plane1.data(), quint32(buffer->plane1.size()));
            chromaDesc.setDataStride(quint32(buffer->stride1));
            updates->uploadTexture(slot.chroma.get(), QRhiTextureUploadDescription({0, 0, chromaDesc}));
        }
    }
#endif
    updates->updateDynamicBuffer(slot.uniforms.get(), 0, 64, matrix.constData());
    updates->updateDynamicBuffer(slot.uniforms.get(), 64, 16, fullFrame);
    cb->beginPass(slot.target.get(), QColor(Qt::black), {1.0f, 0}, updates);
    cb->setGraphicsPipeline(m_yuvPipeline.get());
    cb->setViewport({0, 0, float(size.width()), float(size.height())});
    cb->setShaderResources(slot.bindings.get());
    cb->draw(4);
    cb->endPass();
    return slot.rgb.get();
}

QRhiTexture* FrameCompositor::titleTexture(QRhiCommandBuffer* cb, tve::Id clipId, const tve::ClipText& text,
                                           double seconds, double duration)
{
    TitleTexture& title = m_titles[clipId];
    if (!text.animated())
        seconds = -1.0; // at rest: the same at every moment
    if (title.texture && title.text == text && title.canvas == m_canvasSize && title.seconds == seconds)
        return title.texture.get();
    const QImage image = renderTitle(text, m_canvasSize, seconds, duration);
    if (!title.texture || title.texture->pixelSize() != image.size()) {
        title.texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, image.size()));
        if (!title.texture->create()) {
            title.texture.reset();
            return nullptr;
        }
    }
    QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
    upload->uploadTexture(title.texture.get(), image);
    cb->resourceUpdate(upload);
    title.text = text;
    title.canvas = m_canvasSize;
    title.seconds = seconds;
    return title.texture.get();
}

QRhiTexture* FrameCompositor::drawingTexture(QRhiCommandBuffer* cb, tve::Id clipId, const tve::ClipDrawing& drawing,
                                             double seconds, double duration)
{
    DrawingTexture& drawn = m_drawings[clipId];
    // At rest (all drawn) it looks the same at every moment.
    const bool moving = drawing.drawIn > 0 || drawing.drawOut > 0;
    const bool settled = !moving || (seconds >= drawing.drawIn && seconds <= duration - drawing.drawOut);
    if (settled)
        seconds = -1.0;
    if (drawn.texture && drawn.drawing == drawing && drawn.canvas == m_canvasSize && drawn.seconds == seconds)
        return drawn.texture.get();
    const QImage image = renderDrawing(drawing, m_canvasSize, seconds, duration);
    if (!drawn.texture || drawn.texture->pixelSize() != image.size()) {
        drawn.texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, image.size()));
        if (!drawn.texture->create()) {
            drawn.texture.reset();
            return nullptr;
        }
    }
    QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
    upload->uploadTexture(drawn.texture.get(), image);
    cb->resourceUpdate(upload);
    drawn.drawing = drawing;
    drawn.canvas = m_canvasSize;
    drawn.seconds = seconds;
    return drawn.texture.get();
}

QRhiTexture* FrameCompositor::stillTexture(QRhiCommandBuffer* cb, const std::string& path)
{
    StillTexture& still = m_stills[path];
    still.lastUsed = m_renders;
    if (still.texture)
        return still.texture.get();
    const QImage image = still::read(QString::fromStdString(path));
    if (image.isNull()) {
        m_stills.erase(path);
        return nullptr;
    }
    still.texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, image.size()));
    if (!still.texture->create()) {
        m_stills.erase(path);
        return nullptr;
    }
    if (image.colorSpace().isValid() && image.colorSpace().primaries() == QColorSpace::Primaries::DciP3D65)
        still.colour.primaries = tve::Primaries::DisplayP3;
    QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
    upload->uploadTexture(still.texture.get(), image);
    cb->resourceUpdate(upload);
    return still.texture.get();
}

QRhiTexture* FrameCompositor::stickerTexture(QRhiCommandBuffer* cb, tve::Id clipId, const std::string& path,
                                             double seconds)
{
    StickerTexture& sticker = m_stickers[clipId];
    if (!sticker.animation || sticker.path != path) {
        sticker = StickerTexture{path, stickers::open(QString::fromStdString(path)), -1, nullptr};
        if (!sticker.animation)
            return nullptr;
    }
    tve::LottieAnimation& animation = *sticker.animation;
    const double fps = animation.frameCount() / animation.duration();
    const auto frame = long(std::floor(std::max(seconds, 0.0) * fps));
    if (sticker.texture && sticker.frame == frame)
        return sticker.texture.get();
    // As tall as the canvas (at most 1080 pixels): sharp at full size, not wasteful.
    const QImage image = stickers::frame(animation, double(frame) / fps, std::min(m_canvasSize.height(), 1080));
    if (!sticker.texture || sticker.texture->pixelSize() != image.size()) {
        sticker.texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, image.size()));
        if (!sticker.texture->create())
            return nullptr;
    }
    QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
    upload->uploadTexture(sticker.texture.get(), image);
    cb->resourceUpdate(upload);
    sticker.frame = frame;
    return sticker.texture.get();
}

QRhiTexture* FrameCompositor::personMatte(QRhiCommandBuffer* cb, tve::Id clipId, const tve::DecodedFrame& frame,
                                          const std::optional<tve::FaceBox>& subject)
{
    PersonMatteTexture& matte = m_personMattes[clipId];
    if (matte.texture && matte.frame == frame.pixelBuffer() && matte.pts == frame.pts() && matte.subject == subject)
        return matte.texture.get();
    const tve::PersonMatte found =
        subject ? tve::segmentSubject(frame.pixelBuffer(), *subject) : tve::segmentPeople(frame.pixelBuffer());
    if (!found)
        return nullptr;
    const QSize size(found.width, found.height);
    if (!matte.texture || matte.texture->pixelSize() != size) {
        matte.texture.reset(m_rhi->newTexture(QRhiTexture::R8, size));
        if (!matte.texture->create()) {
            matte.texture.reset();
            return nullptr;
        }
    }
    QRhiTextureSubresourceUploadDescription data(found.pixels.data(), quint32(found.pixels.size()));
    data.setDataStride(quint32(found.width));
    QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
    upload->uploadTexture(matte.texture.get(), QRhiTextureUploadDescription({0, 0, data}));
    cb->resourceUpdate(upload);
    matte.frame = frame.pixelBuffer();
    matte.pts = frame.pts();
    matte.subject = subject;
    return matte.texture.get();
}

QRhiTexture* FrameCompositor::beautyMask(QRhiCommandBuffer* cb, tve::Id clipId, const tve::DecodedFrame& frame)
{
    BeautyMaskTexture& mask = m_beautyMasks[clipId];
    if (mask.frame == frame.pixelBuffer() && mask.pts == frame.pts())
        return mask.faces ? mask.texture.get() : nullptr;
    mask.frame = frame.pixelBuffer();
    mask.pts = frame.pts();
    const std::vector<tve::FaceParts> faces = tve::detectFaceParts(frame.pixelBuffer());
    mask.faces = !faces.empty();
    if (!mask.faces)
        return nullptr;
    // A quarter of the picture's width at most (the edges are soft anyway), 640 at most.
#ifdef __APPLE__
    const std::size_t bufW = CVPixelBufferGetWidth(frame.pixelBuffer());
    const std::size_t bufH = CVPixelBufferGetHeight(frame.pixelBuffer());
#else
    const std::size_t bufW = std::size_t(frame.pixelBuffer()->width);
    const std::size_t bufH = std::size_t(frame.pixelBuffer()->height);
#endif
    const int width = int(std::clamp<std::size_t>(bufW / 4, 64, 640));
    const int height = std::max(1, int(std::lround(double(width) * double(bufH) / double(std::max<std::size_t>(1, bufW)))));
    const tve::BeautyMask drawn = tve::beautyMask(faces, width, height);
    const QSize size(drawn.width, drawn.height);
    if (!mask.texture || mask.texture->pixelSize() != size) {
        mask.texture.reset(m_rhi->newTexture(QRhiTexture::RG8, size));
        if (!mask.texture->create()) {
            mask.texture.reset();
            mask.faces = false;
            return nullptr;
        }
    }
    QRhiTextureSubresourceUploadDescription data(drawn.pixels.data(), quint32(drawn.pixels.size()));
    data.setDataStride(quint32(drawn.width * 2));
    QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
    upload->uploadTexture(mask.texture.get(), QRhiTextureUploadDescription({0, 0, data}));
    cb->resourceUpdate(upload);
    return mask.texture.get();
}

QRhiTexture* FrameCompositor::depthMap(QRhiCommandBuffer* cb, tve::Id clipId, const tve::DecodedFrame& frame,
                                       const tve::DepthOfField& settings, float* focus)
{
    DepthTexture& depth = m_depthMaps[clipId];
    if (depth.frame != frame.pixelBuffer() || depth.pts != frame.pts()) {
        depth.frame = frame.pixelBuffer();
        depth.pts = frame.pts();
        depth.faces.clear();
        depth.facesLooked = false;
        depth.map = tve::estimateDepth(frame.pixelBuffer());
        if (!depth.map)
            return nullptr;
        const QSize size(depth.map.width, depth.map.height);
        if (!depth.texture || depth.texture->pixelSize() != size) {
            depth.texture.reset(m_rhi->newTexture(QRhiTexture::R8, size));
            if (!depth.texture->create()) {
                depth.texture.reset();
                depth.map = {};
                return nullptr;
            }
        }
        QRhiTextureSubresourceUploadDescription data(depth.map.pixels.data(), quint32(depth.map.pixels.size()));
        data.setDataStride(quint32(depth.map.width));
        QRhiResourceUpdateBatch* upload = m_rhi->nextResourceUpdateBatch();
        upload->uploadTexture(depth.texture.get(), QRhiTextureUploadDescription({0, 0, data}));
        cb->resourceUpdate(upload);
    }
    if (!depth.map || !depth.texture)
        return nullptr;
    if (settings.autoFocus && !depth.facesLooked) {
        depth.faces = tve::detectFaces(frame.pixelBuffer());
        depth.facesLooked = true;
    }
    *focus = float(tve::focusNearness(depth.map, settings, depth.faces)) / 255.0f;
    return depth.texture.get();
}

QRhiTexture* FrameCompositor::denoised(QRhiCommandBuffer* cb, tve::Id clipId, QRhiTexture* picture, tve::Ticks frame,
                                       float strength)
{
    DenoiseHistory& history = m_denoise[clipId];
    const QSize size = picture->pixelSize();
    if (history.texture && history.texture->pixelSize() == size && history.frame == frame && history.strength == strength)
        return history.texture.get(); // drawn again (paused, scrubbed back to it)
    // Only the frame right before counts as history (a jump elsewhere starts afresh).
    const tve::Ticks gap = frame - history.frame;
    const bool follows = history.texture && history.texture->pixelSize() == size && history.strength == strength
                      && gap > 0 && gap <= tve::kTicksPerSecond / 10;
    QRhiTexture* result = follows ? m_masks->denoise(cb, picture, history.texture.get(), strength) : picture;
    if (!history.texture || history.texture->pixelSize() != size) {
        history.texture.reset(m_rhi->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::UsedAsTransferSource));
        if (!history.texture->create()) {
            history.texture.reset();
            return result;
        }
    }
    if (result->format() == history.texture->format()) {
        QRhiResourceUpdateBatch* copy = m_rhi->nextResourceUpdateBatch();
        copy->copyTexture(history.texture.get(), result);
        cb->resourceUpdate(copy);
        history.frame = frame;
        history.strength = strength;
    } else {
        history.frame = -1; // (an 8-bit picture: no history kept)
    }
    return result;
}

QRhiTexture* FrameCompositor::render(QRhiCommandBuffer* cb, tve::CompositeFrame& frame, QSize canvas, float seconds,
                                     PreviewOverrides* overrides, std::vector<RetainedGpuTexture>& retained)
{
    if (!isValid())
        return nullptr;
    m_canvasSize = canvas;
    m_compositor->begin(cb, m_canvasSize, m_transparentCanvas);
    m_transitions->begin();
    m_grader->begin();
    m_colour->begin();
    m_sphere->begin();
    m_masks->begin();
    const tve::ColourSpace working = tve::workingSpace(frame.colour);
    std::set<tve::Id> liveClips;
    std::size_t slotIndex = 0;
    std::size_t transitionIndex = 0;

    std::set<tve::Id> liveTitles;
    std::set<tve::Id> liveDrawings;
    std::set<tve::Id> liveStickers;
    std::set<tve::Id> liveMattes;
    std::set<tve::Id> liveBeauty;
    std::set<tve::Id> liveDepth;
    std::set<tve::Id> liveDenoise;
    std::set<tve::Id> liveCanvasClips;
    std::size_t effectCanvasIndex = 0;
    // Each clip's canvas effects, by clip, as clipPicture() leaves them for placement.
    std::map<tve::Id, std::vector<tve::EffectInstance>> canvasEffects;
    // Draws layers onto a canvas (the frame's, or a compound clip's own); defined below.
    std::function<void(std::vector<tve::VideoLayer>&, tve::Compositor&)> drawLayers;
    std::size_t nestedIndex = 0;
    // One clip's picture (decoded video, a still, a title's text, or a compound clip's
    // sequence drawn on a canvas of its own), through its colour, key and masks, and picture
    // effects (with any live preview). Its canvas effects are kept in `canvasEffects` for place().
    // `changed` inside `masks`, `unchanged` elsewhere (the same size): an effect or colour mask.
    std::size_t maskMixIndex = 0;
    const auto keepInside = [&](QRhiCommandBuffer* cb, QRhiTexture* changed, QRhiTexture* unchanged,
                                const std::vector<tve::ClipMask>& masks) -> QRhiTexture* {
        QRhiTexture* inside = m_masks->apply(cb, changed, {}, masks);
        if (m_maskMixes.size() <= maskMixIndex)
            m_maskMixes.push_back(std::make_unique<tve::Compositor>(m_rhi));
        tve::Compositor& mix = *m_maskMixes[maskMixIndex++];
        mix.begin(cb, changed->pixelSize(), true);
        mix.draw(cb, unchanged, tve::ClipVisual{});
        mix.draw(cb, inside, tve::ClipVisual{});
        return mix.result();
    };
    const auto clipPicture = [&](tve::Id clipId, const tve::DecodedFrame& decoded, tve::ClipVisual& visual,
                                 std::vector<tve::ClipEffect> effects, tve::ColorGrade grade, tve::ColorGrade look,
                                 const std::optional<tve::ClipText>& text = std::nullopt,
                                 QRhiTexture* canvasBelow = nullptr, const std::string& stillPath = {},
                                 tve::ChromaKey key = {}, std::vector<tve::ClipMask> masks = {},
                                 double clipSeconds = 0.0, double clipDuration = 0.0,
                                 tve::CompositeFrame* nested = nullptr,
                                 const tve::LayerPeople* people = nullptr,
                                 const tve::LayerMotion* motion = nullptr,
                                 const tve::LayerCursor* cursor = nullptr,
                                 const std::optional<tve::ClipDrawing>* drawing = nullptr,
                                 bool spherical = false) -> QRhiTexture* {
        QRhiTexture* picture = nullptr;
        if (canvasBelow) {
            picture = canvasBelow; // an adjustment layer works on what is under it
        } else if (nested) {
            if (m_nestedCanvases.size() <= nestedIndex)
                m_nestedCanvases.push_back(std::make_unique<tve::Compositor>(m_rhi));
            tve::Compositor& own = *m_nestedCanvases[nestedIndex++];
            own.begin(cb, m_canvasSize, true);
            drawLayers(nested->layers, own);
            picture = own.result();
        } else if (text) {
            picture = titleTexture(cb, clipId, *text, clipSeconds, clipDuration);
            liveTitles.insert(clipId);
        } else if (drawing && *drawing) {
            picture = drawingTexture(cb, clipId, **drawing, clipSeconds, clipDuration);
            liveDrawings.insert(clipId);
        } else if (!stillPath.empty()) {
            if (tve::isLottieFile(stillPath)) {
                picture = stickerTexture(cb, clipId, stillPath, clipSeconds);
                liveStickers.insert(clipId);
            } else {
                picture = stillTexture(cb, stillPath);
            }
        } else if (decoded.pixelBuffer()) {
            picture = convertLayer(cb, slot(slotIndex++), decoded.pixelBuffer(), retained);
        }
        if (!picture)
            return nullptr;
        // Into the working colour space: video as its frames are tagged, a still as its file
        // says, titles, drawings and stickers as SDR Rec.709. (What is under an adjustment
        // layer, and a compound clip's canvas, are in it already.) Same space: no pass.
        if (!canvasBelow && !nested) {
            tve::ColourSpace own;
            if (decoded.pixelBuffer() && !text && !(drawing && *drawing) && stillPath.empty())
                own = tve::bufferColour(decoded.pixelBuffer());
            else if (!stillPath.empty() && !tve::isLottieFile(stillPath) && m_stills.contains(stillPath))
                own = m_stills[stillPath].colour;
            picture = m_colour->apply(cb, picture, tve::conversion(own, working));
        }
        // First of all, on the decoded picture: a dark shot lifted, the depth of field (from a
        // depth map estimated in this very frame), then people (the cutout from a matte found
        // in this very frame, then covered faces), where Vision saw them.
        if (people && decoded.pixelBuffer()) {
            picture = m_masks->night(cb, picture, people->night);
            if (people->depth.active()) {
                liveDepth.insert(clipId);
                float focus = 1.0f;
                if (QRhiTexture* depth = depthMap(cb, clipId, decoded, people->depth, &focus))
                    picture = m_masks->depthBlur(cb, picture, depth, people->depth, focus);
            }
            if (people->cutout.enabled) {
                liveMattes.insert(clipId);
                picture = m_masks->cutout(cb, picture, personMatte(cb, clipId, decoded, people->subject), people->cutout);
            }
            picture = m_masks->coverFaces(cb, picture, people->faces, people->cover, people->amount);
            if (people->beauty.active()) {
                liveBeauty.insert(clipId);
                picture = m_masks->beauty(cb, picture, beautyMask(cb, clipId, decoded), people->beauty);
            }
        }
        // Motion: steadied and evened out, then denoised over time (steady frames denoise best).
        if (motion && decoded.pixelBuffer()) {
            if (motion->warps()) {
                const std::array<float, 4> correction = motion->steady
                                                            ? std::array<float, 4>{motion->dx, motion->dy, motion->angle, motion->scale}
                                                            : std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f};
                picture = m_masks->steady(cb, picture, motion->steady ? motion->zoom : 1.0f, correction, motion->gain);
            }
            if (motion->denoise > 0.0f) {
                liveDenoise.insert(clipId);
                picture = denoised(cb, clipId, picture, decoded.pts(), motion->denoise);
            }
        }
        if (overrides) {
            overrides->apply(clipId, visual, effects, grade, look);
            overrides->applyKeying(clipId, key, masks);
        }
        // 360° media: a flat view of it for a flat canvas (its direction and field of view),
        // or, on a 360° canvas, the sphere turned to that direction.
        if (spherical && !canvasBelow && !nested)
            picture = frame.spherical ? m_sphere->turn(cb, picture, visual.sphere)
                                      : m_sphere->reframe(cb, picture, visual.sphere, m_canvasSize);
        // Masks keeping the colour or the effects to inside them (the rest cut the picture).
        std::vector<tve::ClipMask> colourMasks, effectMasks;
        std::erase_if(masks, [&](const tve::ClipMask& m) {
            if (m.target == tve::MaskTarget::Colour)
                colourMasks.push_back(m);
            else if (m.target == tve::MaskTarget::Effects)
                effectMasks.push_back(m);
            return m.target != tve::MaskTarget::Picture;
        });
        if (canvasBelow)
            colourMasks.clear(), effectMasks.clear(); // (an adjustment layer covers the canvas)
        if (!text && !m_ungraded) { // colour first (the look, then the grade), then the key and masks, then effects
            QRhiTexture* uncoloured = picture;
            picture = m_grader->apply(cb, picture, look);
            picture = m_grader->apply(cb, picture, grade);
            picture = m_masks->protectSkin(cb, picture, uncoloured, float(grade.protectSkin));
            if (!colourMasks.empty() && picture != uncoloured)
                picture = keepInside(cb, picture, uncoloured, colourMasks);
        }
        if (!canvasBelow)
            picture = m_masks->apply(cb, picture, key, masks);
        // A screen recording's cursor effects, on the picture as it now is.
        if (cursor && cursor->show && decoded.pixelBuffer())
            picture = m_masks->drawCursor(cb, picture, cursor->x, cursor->y, cursor->size, cursor->ring, cursor->highlight,
                                          cursor->spotlight);
        std::vector<tve::EffectInstance> instances;
        canvasEffects.erase(clipId);
        for (const tve::ClipEffect& effect : effects) {
            const tve::LoadedEffect* loaded = tve::EffectLibrary::builtIn().find(effect.effectId);
            // On an adjustment layer the picture is the canvas already.
            if (loaded && loaded->manifest.space == tve::EffectSpace::Canvas && !canvasBelow)
                canvasEffects[clipId].push_back(toInstance(effect));
            else
                instances.push_back(toInstance(effect));
        }
        if (!instances.empty()) {
            auto& chain = m_clipChains[clipId];
            if (!chain)
                chain = std::make_unique<tve::EffectChain>(m_rhi, tve::EffectLibrary::builtIn());
            chain->setInstances(std::move(instances));
            QRhiTexture* unaffected = picture;
            picture = chain->process(cb, picture, seconds);
            if (!effectMasks.empty() && picture != unaffected)
                picture = keepInside(cb, picture, unaffected, effectMasks);
            liveClips.insert(clipId);
        }
        return picture;
    };
    // Draws a clip's picture onto `target` by `visual`: directly, or, with canvas effects or
    // motion blur (`blur`: its placements across the shutter, averaged), placed on a
    // transparent canvas of its own first.
    const auto place = [&](tve::Compositor& target, tve::Id clipId, QRhiTexture* picture, tve::ClipVisual visual,
                           const std::vector<tve::ClipVisual>* blur = nullptr) {
        const auto found = canvasEffects.find(clipId);
        const bool effectsAfter = found != canvasEffects.end() && !found->second.empty();
        const bool blurred = blur && blur->size() > 1;
        if (!effectsAfter && !blurred) {
            target.draw(cb, picture, visual);
            return;
        }
        if (m_effectCanvases.size() <= effectCanvasIndex)
            m_effectCanvases.push_back(std::make_unique<tve::Compositor>(m_rhi));
        tve::Compositor& own = *m_effectCanvases[effectCanvasIndex++];
        tve::ClipVisual whole;
        whole.blend = visual.blend;
        visual.blend = tve::BlendMode::Normal;
        own.begin(cb, m_canvasSize, true);
        if (blurred) {
            for (tve::ClipVisual sample : *blur) {
                sample.blend = tve::BlendMode::Accumulate;
                sample.opacity = visual.opacity / double(blur->size());
                own.draw(cb, picture, sample);
            }
        } else {
            own.draw(cb, picture, visual);
        }
        if (!effectsAfter) {
            target.draw(cb, own.result(), whole);
            return;
        }
        // Where the placed picture lies on the canvas, for effects that fill around it.
        const tve::LayerPlacement placement = tve::placeLayer(visual, m_canvasSize.width(), m_canvasSize.height(),
                                                              picture->pixelSize().width(), picture->pixelSize().height());
        tve::EffectBounds bounds{1.0f, 1.0f, 0.0f, 0.0f};
        for (const double u : {placement.cropRect[0], placement.cropRect[2]}) {
            for (const double v : {placement.cropRect[1], placement.cropRect[3]}) {
                const auto at = placement.toCanvas(u, v);
                const auto x = float(std::clamp(at[0], 0.0, 1.0));
                const auto y = float(std::clamp(at[1], 0.0, 1.0));
                bounds = {std::min(bounds[0], x), std::min(bounds[1], y), std::max(bounds[2], x), std::max(bounds[3], y)};
            }
        }
        auto& chain = m_canvasChains[clipId];
        if (!chain)
            chain = std::make_unique<tve::EffectChain>(m_rhi, tve::EffectLibrary::builtIn());
        chain->setInstances(found->second);
        liveCanvasClips.insert(clipId);
        target.draw(cb, chain->process(cb, own.result(), seconds, bounds), whole);
    };

    std::size_t matteIndex = 0;
    drawLayers = [&](std::vector<tve::VideoLayer>& layers, tve::Compositor& target) {
        for (std::size_t index = 0; index < layers.size(); ++index) {
            tve::VideoLayer& layer = layers[index];
            tve::ClipVisual visual = layer.visual;
            if (layer.adjustment) {
                // Grade and filter the canvas so far, then lay the result over it by the layer's
                // opacity (the passes read the canvas before the draw replaces it).
                QRhiTexture* below = target.result();
                QRhiTexture* adjusted =
                    clipPicture(layer.clipId, layer.frame, visual, layer.effects, layer.grade, layer.look, std::nullopt, below);
                if (adjusted && adjusted != below) {
                    tve::ClipVisual cover;
                    cover.opacity = visual.opacity;
                    target.draw(cb, adjusted, cover);
                }
                continue;
            }
            QRhiTexture* picture = clipPicture(layer.clipId, layer.frame, visual, layer.effects, layer.grade, layer.look,
                                               layer.text, nullptr, layer.stillPath, layer.chromaKey, layer.masks,
                                               layer.clipSeconds, layer.clipDuration, layer.nested.get(), &layer.people,
                                               &layer.motion, &layer.cursor, &layer.drawing, layer.spherical);
            // Track matte: the layer just above is the matte, placed by itself, and not drawn.
            tve::VideoLayer* matteLayer = index + 1 < layers.size() ? &layers[index + 1] : nullptr;
            if (layer.matte != tve::MatteMode::None && !layer.transition && matteLayer && !matteLayer->transition
                && !matteLayer->adjustment) {
                ++index;
                tve::ClipVisual matteVisual = matteLayer->visual;
                QRhiTexture* matte =
                    clipPicture(matteLayer->clipId, matteLayer->frame, matteVisual, matteLayer->effects, matteLayer->grade,
                                matteLayer->look, matteLayer->text, nullptr, matteLayer->stillPath, matteLayer->chromaKey,
                                matteLayer->masks, matteLayer->clipSeconds, matteLayer->clipDuration,
                                matteLayer->nested.get(), &matteLayer->people, &matteLayer->motion, &matteLayer->cursor,
                                &matteLayer->drawing, matteLayer->spherical);
                if (!picture)
                    continue;
                if (m_matteCanvases.size() <= matteIndex)
                    m_matteCanvases.push_back({std::make_unique<tve::Compositor>(m_rhi), std::make_unique<tve::Compositor>(m_rhi)});
                auto& canvases = m_matteCanvases[matteIndex++];
                const tve::BlendMode blend = visual.blend;
                visual.blend = tve::BlendMode::Normal;
                matteVisual.blend = tve::BlendMode::Normal;
                canvases[0]->begin(cb, m_canvasSize, true);
                place(*canvases[0], layer.clipId, picture, visual);
                canvases[1]->begin(cb, m_canvasSize, true);
                if (matte)
                    place(*canvases[1], matteLayer->clipId, matte, matteVisual);
                tve::ClipVisual whole;
                whole.blend = blend;
                target.draw(cb, m_masks->combineMatte(cb, canvases[0]->result(), canvases[1]->result(), layer.matte),
                            whole);
                continue;
            }
            if (!layer.transition) {
                // (While a placement is being dragged, the preview shows it unblurred.)
                const bool blur = !layer.blurVisuals.empty() && visual.transform == layer.visual.transform
                                  && visual.pin == layer.visual.pin;
                if (picture)
                    place(target, layer.clipId, picture, visual, blur ? &layer.blurVisuals : nullptr);
                continue;
            }

            tve::LayerTransition& transition = *layer.transition;
            tve::ClipVisual incomingVisual = transition.visual;
            QRhiTexture* incoming =
                clipPicture(transition.clipId, transition.frame, incomingVisual, transition.effects, transition.grade,
                            transition.look, std::nullopt, nullptr, transition.stillPath, transition.chromaKey,
                            transition.masks, transition.clipSeconds, 0.0, transition.nested.get(), &transition.people,
                            &transition.motion, &transition.cursor, nullptr, transition.spherical);
            if (!picture || !incoming) {
                if (picture || incoming)
                    place(target, picture ? layer.clipId : transition.clipId, picture ? picture : incoming,
                          picture ? visual : incomingVisual);
                continue;
            }
            if (m_transitionCanvases.size() <= transitionIndex)
                m_transitionCanvases.push_back({std::make_unique<tve::Compositor>(m_rhi), std::make_unique<tve::Compositor>(m_rhi)});
            auto& canvases = m_transitionCanvases[transitionIndex++];
            // Each side is placed by itself (blend modes need what is below, which comes after).
            const tve::BlendMode blend = visual.blend == incomingVisual.blend ? visual.blend : tve::BlendMode::Normal;
            visual.blend = tve::BlendMode::Normal;
            incomingVisual.blend = tve::BlendMode::Normal;
            canvases[0]->begin(cb, m_canvasSize, true);
            place(*canvases[0], layer.clipId, picture, visual);
            canvases[1]->begin(cb, m_canvasSize, true);
            place(*canvases[1], transition.clipId, incoming, incomingVisual);
            QRhiTexture* blended = m_transitions->render(cb, transition.transitionId, transition.values, transition.progress,
                                                         canvases[0]->result(), canvases[1]->result(), seconds);
            if (blended) {
                tve::ClipVisual whole;
                whole.blend = blend;
                target.draw(cb, blended, whole);
            } else {
                // Unknown transition (e.g. from a newer version): cut at the half-way point.
                target.draw(cb, transition.progress < 0.5f ? canvases[0]->result() : canvases[1]->result(),
                            tve::ClipVisual{});
            }
        }
    };
    drawLayers(frame.layers, *m_compositor);
    // Drop effect chains and title textures of clips no longer on screen.
    std::erase_if(m_clipChains, [&](const auto& entry) { return !liveClips.contains(entry.first); });
    std::erase_if(m_canvasChains, [&](const auto& entry) { return !liveCanvasClips.contains(entry.first); });
    std::erase_if(m_titles, [&](const auto& entry) { return !liveTitles.contains(entry.first); });
    std::erase_if(m_drawings, [&](const auto& entry) { return !liveDrawings.contains(entry.first); });
    std::erase_if(m_stickers, [&](const auto& entry) { return !liveStickers.contains(entry.first); });
    std::erase_if(m_personMattes, [&](const auto& entry) { return !liveMattes.contains(entry.first); });
    std::erase_if(m_beautyMasks, [&](const auto& entry) { return !liveBeauty.contains(entry.first); });
    std::erase_if(m_depthMaps, [&](const auto& entry) { return !liveDepth.contains(entry.first); });
    std::erase_if(m_denoise, [&](const auto& entry) { return !liveDenoise.contains(entry.first); });
    // Stills stay a while after they leave the screen (scrubbing back and forth), then go.
    std::erase_if(m_stills, [&](const auto& entry) { return m_renders - entry.second.lastUsed > 120; });
    ++m_renders;
    return m_compositor->result();
}

