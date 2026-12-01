#pragma once

#include "analysis/DepthVision.h"
#include "decode/LottieAnimation.h"
#include "playback/CompositeFrame.h"

#include <QSize>
#include <rhi/qshader.h>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
using RetainedGpuTexture = CFTypeRef;
inline void releaseRetainedTextures(std::vector<RetainedGpuTexture>& retained)
{
    for (CFTypeRef texture : retained) {
        if (texture)
            CFRelease(texture);
    }
    retained.clear();
}
#else
using RetainedGpuTexture = const void*;
inline void releaseRetainedTextures(std::vector<RetainedGpuTexture>& retained)
{
    retained.clear();
}
#endif

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <vector>

class PreviewOverrides;
class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;
class QRhiTextureRenderTarget;

namespace tve {
class Compositor;
class EffectChain;
class TransitionRenderer;
class ColorGrader;
class ColourPass;
class SpherePass;
class MaskRenderer;
}

// Draws composite frames onto the project canvas on the GPU (Metal), for the preview and
// for export alike:
//   1. each layer: YUV → RGB at the layer's own resolution (zero-copy from its
//      CVPixelBuffer), or a title's text; converted from its own colour space into the
//      project's working one (frame.colour); a 360° clip reframed to a flat view (or, in a
//      360° project, turned); then that clip's colour and effects
//   2. the compositor draws the layers onto the canvas (placement, crop, opacity, blend).
//      A clip with canvas effects (shadows, borders, fills) is placed on a transparent
//      canvas of its own first, those effects run there, and the result is drawn.
//      A layer in a transition places each of its two clips on a transparent canvas of
//      its own, blends them with the transition, and draws the result.
class FrameCompositor {
public:
    explicit FrameCompositor(QRhi* rhi);
    ~FrameCompositor();

    FrameCompositor(const FrameCompositor&) = delete;
    FrameCompositor& operator=(const FrameCompositor&) = delete;

    // False if the device is unusable or the shaders are missing.
#ifdef __APPLE__
    bool isValid() const { return m_textureCache != nullptr && m_videoFrag.isValid(); }
#else
    bool isValid() const { return m_rhi != nullptr && m_videoFrag.isValid(); }
#endif

    // Records the passes drawing `frame` on a canvas of `canvas` pixels (call outside a
    // render pass) and returns the canvas, valid until the next render(). `overrides`, if
    // given, replaces clips' committed visuals and effects (live preview). On macOS, Metal
    // textures made from the frame's pixel buffers are appended to `retained`: release
    // them via releaseRetainedTextures() once the GPU has finished with this frame.
    QRhiTexture* render(QRhiCommandBuffer* cb, tve::CompositeFrame& frame, QSize canvas, float seconds,
                        PreviewOverrides* overrides, std::vector<RetainedGpuTexture>& retained);

    // Leaves out every clip's colour grade and look (the "before" of a comparison).
    void setUngraded(bool on) { m_ungraded = on; }
    // Starts the canvas transparent rather than black (the preview's transparency grid).
    void setTransparentCanvas(bool on) { m_transparentCanvas = on; }

    // Forgets per-clip state (effect chains, title textures), e.g. for a new project.
    void reset();
    // Lets Core Video recycle textures of pixel buffers no longer in use.
    void flushTextureCache();

private:
    // Per layer position within a frame: every pass of a frame is recorded before the GPU
    // runs it, so each layer needs its own textures, uniforms and bindings.
    struct LayerSlot {
        std::unique_ptr<QRhiTexture> luma;
        std::unique_ptr<QRhiTexture> chroma;
        std::unique_ptr<QRhiBuffer> uniforms;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
        std::unique_ptr<QRhiTexture> rgb;
        std::unique_ptr<QRhiTextureRenderTarget> target;
    };
    // Titles on screen: their text drawn at canvas size, redrawn only when it changes (an
    // animated title: when its moment changes).
    struct TitleTexture {
        tve::ClipText text;
        QSize canvas;
        double seconds = -1.0;
        std::unique_ptr<QRhiTexture> texture;
    };
    struct DrawingTexture {
        tve::ClipDrawing drawing;
        QSize canvas;
        double seconds = -1.0;
        std::unique_ptr<QRhiTexture> texture;
    };

    LayerSlot& slot(std::size_t index);
    // YUV → RGB of one layer into its slot's texture; nullptr if the buffer is unusable.
    QRhiTexture* convertLayer(QRhiCommandBuffer* cb, LayerSlot& slot, tve::PixelBufferRef buffer,
                              std::vector<RetainedGpuTexture>& retained);
    QRhiTexture* titleTexture(QRhiCommandBuffer* cb, tve::Id clipId, const tve::ClipText& text, double seconds,
                              double duration);
    // A drawing's picture at a moment (redrawn while it is being drawn on or taken off).
    QRhiTexture* drawingTexture(QRhiCommandBuffer* cb, tve::Id clipId, const tve::ClipDrawing& drawing, double seconds,
                                double duration);
    // A still image's picture, read once and kept while it is in use (and a few after).
    QRhiTexture* stillTexture(QRhiCommandBuffer* cb, const std::string& path);
    // A sticker's (Lottie) frame `seconds` into its clip, drawn when the frame changes.
    QRhiTexture* stickerTexture(QRhiCommandBuffer* cb, tve::Id clipId, const std::string& path, double seconds);
    // A clip's picture denoised over time against its previous frame (when the frame just
    // drawn was the one before this; the same frame again: as drawn last time).
    QRhiTexture* denoised(QRhiCommandBuffer* cb, tve::Id clipId, QRhiTexture* picture, tve::Ticks frame, float strength);
    // The person matte of a clip's decoded frame (Vision), found once per frame.
    // With a subject (smart cutout): what stands out under its box instead of people.
    QRhiTexture* personMatte(QRhiCommandBuffer* cb, tve::Id clipId, const tve::DecodedFrame& frame,
                             const std::optional<tve::FaceBox>& subject);
    // Where the beauty filter works in a clip's decoded frame: the faces' skin and teeth from
    // Vision's landmarks (tve::beautyMask), found once per frame; null when there are no faces.
    QRhiTexture* beautyMask(QRhiCommandBuffer* cb, tve::Id clipId, const tve::DecodedFrame& frame);
    // A clip's decoded frame's depth (tve::estimateDepth), estimated once per frame, and the
    // nearness to focus at (0..1; autofocus looks for faces in the frame); null without the
    // depth model.
    QRhiTexture* depthMap(QRhiCommandBuffer* cb, tve::Id clipId, const tve::DecodedFrame& frame,
                          const tve::DepthOfField& settings, float* focus);

    QRhi* m_rhi;
#ifdef __APPLE__
    void* m_textureCache = nullptr; // CVMetalTextureCacheRef
#endif
    std::unique_ptr<QRhiSampler> m_sampler;
    QShader m_videoVert;
    QShader m_videoFrag;
    QSize m_canvasSize;
    bool m_ungraded = false;
    bool m_transparentCanvas = false;

    std::vector<LayerSlot> m_slots;
    std::unique_ptr<QRhiGraphicsPipeline> m_yuvPipeline;
    std::unique_ptr<QRhiRenderPassDescriptor> m_layerRenderPass;

    std::unique_ptr<tve::Compositor> m_compositor;
    // Per transition within a frame: the outgoing and incoming clips' own canvases.
    std::vector<std::array<std::unique_ptr<tve::Compositor>, 2>> m_transitionCanvases;
    std::unique_ptr<tve::TransitionRenderer> m_transitions;
    std::unique_ptr<tve::ColorGrader> m_grader;
    std::unique_ptr<tve::ColourPass> m_colour;
    std::unique_ptr<tve::SpherePass> m_sphere;
    std::unique_ptr<tve::MaskRenderer> m_masks;
    // Per matted layer within a frame: the layer's and its matte's own canvases.
    std::vector<std::array<std::unique_ptr<tve::Compositor>, 2>> m_matteCanvases;
    std::map<tve::Id, TitleTexture> m_titles;
    std::map<tve::Id, DrawingTexture> m_drawings;
    struct StillTexture {
        std::unique_ptr<QRhiTexture> texture;
        tve::ColourSpace colour; // a Display P3 photo's, or SDR Rec.709
        std::uint64_t lastUsed = 0; // render count
    };
    std::map<std::string, StillTexture> m_stills;
    struct StickerTexture {
        std::string path;
        std::unique_ptr<tve::LottieAnimation> animation;
        long frame = -1;
        std::unique_ptr<QRhiTexture> texture;
    };
    std::map<tve::Id, StickerTexture> m_stickers;
    struct PersonMatteTexture {
        const void* frame = nullptr; // the pixel buffer it was found in (with its time)
        tve::Ticks pts = -1;
        std::optional<tve::FaceBox> subject;
        std::unique_ptr<QRhiTexture> texture;
    };
    std::map<tve::Id, PersonMatteTexture> m_personMattes;
    struct BeautyMaskTexture {
        const void* frame = nullptr;
        tve::Ticks pts = -1;
        bool faces = false;
        std::unique_ptr<QRhiTexture> texture;
    };
    std::map<tve::Id, BeautyMaskTexture> m_beautyMasks;
    struct DepthTexture {
        const void* frame = nullptr;
        tve::Ticks pts = -1;
        tve::DepthMap map; // (kept: the focus point can move without estimating again)
        std::vector<tve::FaceBox> faces; // found in the same frame, for autofocus
        bool facesLooked = false;
        std::unique_ptr<QRhiTexture> texture;
    };
    std::map<tve::Id, DepthTexture> m_depthMaps;
    struct DenoiseHistory {
        std::unique_ptr<QRhiTexture> texture; // the last frame drawn, denoised
        tve::Ticks frame = -1;
        float strength = 0.0f;
    };
    std::map<tve::Id, DenoiseHistory> m_denoise;
    std::uint64_t m_renders = 0;
    std::map<tve::Id, std::unique_ptr<tve::EffectChain>> m_clipChains;
    std::map<tve::Id, std::unique_ptr<tve::EffectChain>> m_canvasChains; // canvas effects
    // Per clip with canvas effects within a frame: its own canvas.
    std::vector<std::unique_ptr<tve::Compositor>> m_effectCanvases;
    std::vector<std::unique_ptr<tve::Compositor>> m_maskMixes; // effect and colour masks
    // Per compound clip within a frame: the canvas its sequence is drawn on.
    std::vector<std::unique_ptr<tve::Compositor>> m_nestedCanvases;
};
