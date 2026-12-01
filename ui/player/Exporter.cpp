#include "Exporter.h"

#include "Language.h"
#include "FrameCompositor.h"
#include "RhiFactory.h"
#include "StillRenderer.h"

#include "decode/AudioDecoder.h"
#include "encode/LivePhoto.h"
#include "gpu/ColourPass.h"
#include "gpu/Compositor.h"
#include "audio/dsp/Biquad.h"
#include "playback/AutoreleasePool.h"
#include "playback/TimelineAudio.h"
#include "playback/TimelinePlayback.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace {

using namespace std::chrono_literals;

QShader loadShader(const QString& name)
{
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

// One NV12 or P010 plane: a render target of the plane's size and format, drawn from the
// finished picture by export_yuv.frag.
struct PlanePass {
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiTextureRenderTarget> target;
    std::unique_ptr<QRhiRenderPassDescriptor> renderPass;
    std::unique_ptr<QRhiBuffer> uniforms;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline;
    QRhiTexture* boundInput = nullptr;

    bool create(QRhi* rhi, QRhiTexture::Format format, QSize size)
    {
        texture.reset(rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        if (!texture->create())
            return false;
        target.reset(rhi->newTextureRenderTarget({texture.get()}));
        renderPass.reset(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(renderPass.get());
        uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 32));
        bindings.reset(rhi->newShaderResourceBindings());
        return target->create() && uniforms->create();
    }

    bool bind(QRhi* rhi, QRhiTexture* input, QRhiSampler* sampler, const QShader& vertex, const QShader& fragment)
    {
        if (pipeline && boundInput == input)
            return true;
        bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(
                0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, input, sampler),
        });
        if (!bindings->create())
            return false;
        boundInput = input;
        if (!pipeline) {
            pipeline.reset(rhi->newGraphicsPipeline());
            pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
            pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex}, {QRhiShaderStage::Fragment, fragment}});
            pipeline->setVertexInputLayout({});
            pipeline->setShaderResourceBindings(bindings.get());
            pipeline->setRenderPassDescriptor(renderPass.get());
            if (!pipeline->create()) {
                pipeline.reset();
                return false;
            }
        }
        return true;
    }

    void draw(QRhi* rhi, QRhiCommandBuffer* cb, int plane, bool hdr)
    {
        const QSize size = texture->pixelSize();
        struct {
            float texelSize[2];
            float time;
            float flipY;
            std::int32_t plane;
            std::int32_t hdr;
            float padding[2];
        } u{{1.0f / float(size.width()), 1.0f / float(size.height())}, 0.0f, rhi->isYUpInNDC() ? 1.0f : 0.0f, plane,
            hdr ? 1 : 0, {}};
        QRhiResourceUpdateBatch* updates = rhi->nextResourceUpdateBatch();
        updates->updateDynamicBuffer(uniforms.get(), 0, sizeof u, &u);
        cb->beginPass(target.get(), Qt::black, {1.0f, 0}, updates);
        cb->setGraphicsPipeline(pipeline.get());
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources(bindings.get());
        cb->draw(4);
        cb->endPass();
    }
};

// Copies a readback into rows of `width` bytes (the readback may pad its rows).
std::vector<std::uint8_t> packedRows(const QRhiReadbackResult& result, int width, int height)
{
    std::vector<std::uint8_t> rows(std::size_t(width) * std::size_t(height));
    const qsizetype stride = height > 0 ? result.data.size() / height : 0;
    for (int y = 0; y < height && stride >= width; ++y)
        std::memcpy(rows.data() + std::size_t(y) * std::size_t(width), result.data.constData() + y * stride, std::size_t(width));
    return rows;
}

} // namespace

QString Exporter::livePhotoStill(const QString& moviePath)
{
    const QFileInfo movie(moviePath);
    return movie.dir().filePath(movie.completeBaseName() + QStringLiteral(".heic"));
}

Exporter::Result Exporter::run(std::shared_ptr<const tve::Project> project, const QString& path, const Options& options,
                               const std::function<bool(double)>& progress)
{
    if (!options.livePhotoKey && options.targetBytes > 0) {
        Options attempt = options;
        for (int pass = 0;; ++pass) {
            Result result = render(project, path, attempt, progress);
            if (!result.ok)
                return result;
            const qint64 size = QFileInfo(path).size();
            if (size <= options.targetBytes)
                return result;
            if (pass == 2) {
                QFile::remove(path);
                return Result{false, QStringLiteral("Could not get it under %1 MB (it came out at %2 MB): the pictures "
                                                    "need more than that. Choose a larger size or a smaller picture.")
                                         .arg(QLocale().toString(double(options.targetBytes) / 1e6, 'f', 1))
                                         .arg(QLocale().toString(double(size) / 1e6, 'f', 1))};
            }
            // Over by some share: the pictures get that much less (and a little more off).
            const double scale = double(options.targetBytes) / double(size) * 0.97;
            const auto bitrate = std::max<std::int64_t>(100'000, std::int64_t(double(attempt.settings.videoBitrate) * scale));
            attempt.settings.videoBitrate = attempt.settings.maxVideoBitrate = bitrate;
        }
    }
    if (!options.livePhotoKey)
        return render(project, path, options, progress);

    // A Live Photo: the movie rendered beside it first, then copied with the content
    // identifier and the key photo's moment; the key photo rendered at that moment.
    const QString part = path + QStringLiteral(".part.mov");
    const QString still = livePhotoStill(path);
    Result result = render(project, part, options, [&](double done) { return !progress || progress(done * 0.95); });
    if (!result.ok) {
        QFile::remove(part);
        return result;
    }
    const auto fail = [&](const QString& message) {
        QFile::remove(part);
        QFile::remove(path);
        QFile::remove(still);
        return Result{false, message};
    };
    const std::string identifier = tve::livephoto::newIdentifier();
    const tve::Ticks from = std::clamp<tve::Ticks>(options.from, 0, project->duration());
    std::string error;
    if (!tve::livephoto::writeMovie(part.toStdString(), path.toStdString(), identifier, *options.livePhotoKey - from, &error))
        return fail(coreText(error));
    QFile::remove(part);

    StillRenderer renderer;
    const QSize size(options.settings.width, options.settings.height);
    QImage photo = renderer.isValid() ? renderer.render(project, *options.livePhotoKey, size) : QImage();
    if (photo.isNull())
        return fail(QStringLiteral("could not render the key photo"));
    photo = photo.convertToFormat(QImage::Format_RGBA8888);
    if (!tve::livephoto::writeStill(still.toStdString(), photo.constBits(), photo.width(), photo.height(),
                                    std::size_t(photo.bytesPerLine()), identifier, &error))
        return fail(coreText(error));

    if (options.addToPhotos) {
        // (Tests name a folder to stand in for the library.)
        const QString library = qEnvironmentVariable("TVE_LIVE_PHOTO_LIBRARY");
        if (!library.isEmpty()) {
            QDir().mkpath(library);
            QFile::copy(still, QDir(library).filePath(QFileInfo(still).fileName()));
            QFile::copy(path, QDir(library).filePath(QFileInfo(path).fileName()));
        } else if (!tve::livephoto::addToPhotos(still.toStdString(), path.toStdString(), &error)) {
            // The files are made; only Photos said no.
            return Result{false, QStringLiteral("Saved, but not added to Photos: %1").arg(coreText(error))};
        }
    }
    if (progress)
        progress(1.0);
    return Result{true, {}};
}

Exporter::Result Exporter::render(std::shared_ptr<const tve::Project> project, const QString& path, const Options& options,
                                  const std::function<bool(double)>& progress)
{
    Result result;
    const tve::MediaSettings& settings = options.settings;
    const tve::Ticks from = std::clamp<tve::Ticks>(options.from, 0, project->duration());
    const tve::Ticks to = options.to > from ? std::min(options.to, project->duration()) : project->duration();
    if (to <= from) {
        result.error = QStringLiteral("nothing to export in that range");
        return result;
    }
    const tve::Ticks duration = to - from;
    std::string error;
    // The chapter markers in the range become the file's chapters.
    tve::MediaSettings fileSettings = settings;
    fileSettings.chapters = project->chapters(from, to);
    auto writer = tve::MediaWriter::open(path.toStdString(), fileSettings, &error);
    if (!writer) {
        result.error = coreText(error);
        return result;
    }
    const auto abandon = [&](const QString& message) {
        writer.reset();
        QFile::remove(path);
        result.error = message;
        return result;
    };

    // Loudness normalization: measure the mix over the range, then play it louder or quieter
    // by the difference, the limiter catching peaks the gain pushes past -1 dBFS.
    float loudnessGain = 1.0f;
    std::unique_ptr<tve::dsp::Processor> limiter;
    const bool sound = settings.hasAudio() || !settings.hasVideo();
    if (options.loudnessTarget && sound) {
        const double measured = tve::measureLoudness(project, from, to);
        if (std::isfinite(measured)) {
            loudnessGain = tve::dsp::dbToGain(std::clamp(*options.loudnessTarget - measured, -24.0, 24.0));
            const tve::dsp::ProcessorInfo& info = *tve::dsp::findProcessor("limiter");
            limiter = info.make();
            limiter->configure(info.complete({{"ceiling", -1.0f}}));
        }
    }
    tve::TimelineAudio mixer;
    if (sound)
        mixer.restart(project, from);
    std::int64_t samplesWritten = 0;
    std::vector<float> silence;
    // Sound up to `wanted` samples into the range.
    const auto writeSoundUntil = [&](std::int64_t wanted) -> std::optional<QString> {
        while (sound && samplesWritten < wanted) {
            if (auto chunk = mixer.queue().tryPop()) {
                if (limiter) {
                    for (float& sample : chunk->samples)
                        sample *= loudnessGain;
                    limiter->process(chunk->samples.data(), tve::AudioChunk::kFrames);
                }
                const int frames = int(std::min<std::int64_t>(tve::AudioChunk::kFrames, wanted - samplesWritten));
                if (!writer->writeAudio(chunk->samples.data(), frames))
                    return coreText(writer->lastError());
                samplesWritten += frames;
            } else if (mixer.producerFinished() && mixer.queue().size() == 0) {
                const int frames = int(wanted - samplesWritten);
                silence.assign(std::size_t(frames) * tve::audio::kChannels, 0.0f);
                if (!writer->writeAudio(silence.data(), frames))
                    return coreText(writer->lastError());
                samplesWritten = wanted;
            } else {
                std::this_thread::sleep_for(1ms);
            }
        }
        return std::nullopt;
    };

    if (!settings.hasVideo()) {
        // Sound only: no pictures to render.
        const std::int64_t total = tve::audio::samplesFromTicks(duration);
        constexpr std::int64_t kStep = 48000 / 10;
        for (std::int64_t done = 0; done < total;) {
            done = std::min(total, done + kStep);
            if (auto failed = writeSoundUntil(done))
                return abandon(*failed);
            if (progress && !progress(double(done) / double(total)))
                return abandon(QString()); // cancelled
        }
        if (!writer->finish())
            return abandon(coreText(writer->lastError()));
        result.ok = true;
        return result;
    }

    std::unique_ptr<QRhi> rhi = tve::rhi::createOffscreen();
    if (!rhi)
        return abandon(QStringLiteral("cannot use the GPU"));
    // Members of the GPU objects must go before the device, so keep them in this scope.
    {
        FrameCompositor compositor(rhi.get());
        if (!compositor.isValid())
            return abandon(QStringLiteral("cannot set up the renderer"));
        const QSize canvas(project->settings.width, project->settings.height);
        const QSize output(settings.width, settings.height);
        const bool rgba = tve::pictureInput(settings) == tve::PictureInput::Rgba;
        const bool hdr = tve::pictureInput(settings) == tve::PictureInput::P010;
        // From the project's working colour to the file's: HDR as it is (or PQ ↔ HLG), else
        // SDR Rec.709 (an HDR project's highlights rolled off).
        const tve::ColourConversion toFile =
            tve::conversion(tve::workingSpace(project->settings.colour),
                            tve::workingSpace(hdr ? settings.colour : tve::ProjectColour::Sdr));
        tve::ColourPass fileColour(rhi.get());
        tve::Compositor scaler(rhi.get());
        const QShader vertex = loadShader(QStringLiteral(":/effects/common/fullscreen.vert.qsb"));
        const QShader fragment = loadShader(QStringLiteral(":/shaders/export_yuv.frag.qsb"));
        std::unique_ptr<QRhiSampler> sampler(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                                             QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        // NV12 or P010 as two planes, or 8-bit RGBA as one.
        PlanePass luma;
        PlanePass chroma;
        if (!sampler->create() || !vertex.isValid() || !fragment.isValid()
            || !luma.create(rhi.get(), rgba ? QRhiTexture::RGBA8 : hdr ? QRhiTexture::R16 : QRhiTexture::R8, output)
            || (!rgba && !chroma.create(rhi.get(), hdr ? QRhiTexture::RG16 : QRhiTexture::RG8, output / 2)))
            return abandon(QStringLiteral("cannot set up the renderer"));
        // Another shape than the canvas: letterboxed, or (fill) scaled up to cover it and cropped.
        tve::ClipVisual placement;
        if (options.fill) {
            const double canvasAspect = double(canvas.width()) / canvas.height();
            const double outputAspect = double(output.width()) / output.height();
            placement.transform.scale = std::max(canvasAspect / outputAspect, outputAspect / canvasAspect);
        }

        // Pictures: the timeline playback engine, never started, produces every frame
        // as fast as it can. Sound: the mixer, likewise.
        tve::TimelinePlayback playback;
        playback.setParallelDecoding(false);
        playback.setProject(project);
        if (from > 0)
            playback.seek(from);
        const tve::Ticks frameTicks = tve::frameDuration(settings.frameRate);
        const std::int64_t totalFrames = std::max<std::int64_t>(1, (duration + frameTicks - 1) / frameTicks);
        tve::CompositeFrame current{0, {}};

        for (std::int64_t n = 0; n < totalFrames; ++n) {
            {
                tve::AutoreleasePool pool; // each frame's Metal and Core Video objects go with it on macOS
                const tve::Ticks time = from + n * frameTicks;
                // The newest composite at or before this frame's time (a gap keeps its black).
                for (;;) {
                    const auto front = playback.queue().frontPts();
                    if (front && *front <= time) {
                        int skipped = 0;
                        current = std::move(*playback.queue().takeLatestDue(time, skipped));
                        continue;
                    }
                    if (front || playback.producerFinished())
                        break;
                    std::this_thread::sleep_for(1ms);
                }

                QRhiCommandBuffer* cb = nullptr;
                if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
                    return abandon(QStringLiteral("the GPU stopped responding"));
                std::vector<RetainedGpuTexture> retained;
                QRhiTexture* picture = compositor.render(cb, current, canvas, float(tve::toSeconds(time)), nullptr, retained);
                fileColour.begin();
                picture = fileColour.apply(cb, picture, toFile);
                if (picture && (output != canvas || options.fill)) {
                    scaler.begin(cb, output);
                    scaler.draw(cb, picture, placement);
                    picture = scaler.result();
                }
                QRhiReadbackResult lumaData;
                QRhiReadbackResult chromaData;
                if (picture && luma.bind(rhi.get(), picture, sampler.get(), vertex, fragment)
                    && (rgba || chroma.bind(rhi.get(), picture, sampler.get(), vertex, fragment))) {
                    luma.draw(rhi.get(), cb, rgba ? 2 : 0, hdr);
                    if (!rgba)
                        chroma.draw(rhi.get(), cb, 1, hdr);
                    QRhiResourceUpdateBatch* readback = rhi->nextResourceUpdateBatch();
                    readback->readBackTexture({luma.texture.get()}, &lumaData);
                    if (!rgba)
                        readback->readBackTexture({chroma.texture.get()}, &chromaData);
                    cb->resourceUpdate(readback);
                }
                const bool ended = rhi->endOffscreenFrame() == QRhi::FrameOpSuccess; // waits for the GPU
                releaseRetainedTextures(retained);
                compositor.flushTextureCache();
                if (!ended || lumaData.data.isEmpty() || (!rgba && chromaData.data.isEmpty()))
                    return abandon(QStringLiteral("rendering frame %1 failed").arg(n));

                if (rgba) {
                    const auto rows = packedRows(lumaData, output.width() * 4, output.height());
                    if (!writer->writeVideoRgba(rows.data(), output.width() * 4))
                        return abandon(coreText(writer->lastError()));
                } else if (hdr) {
                    const auto y = packedRows(lumaData, output.width() * 2, output.height());
                    const auto uv = packedRows(chromaData, output.width() * 2, output.height() / 2); // width/2 × 4 bytes
                    if (!writer->writeVideoP010(reinterpret_cast<const std::uint16_t*>(y.data()), output.width(),
                                                reinterpret_cast<const std::uint16_t*>(uv.data()), output.width()))
                        return abandon(coreText(writer->lastError()));
                } else {
                    const auto y = packedRows(lumaData, output.width(), output.height());
                    const auto uv = packedRows(chromaData, output.width(), output.height() / 2); // width/2 × 2 bytes
                    if (!writer->writeVideo(y.data(), output.width(), uv.data(), output.width()))
                        return abandon(coreText(writer->lastError()));
                }

                // Sound up to the end of this frame.
                if (auto failed = writeSoundUntil(tve::audio::samplesFromTicks(std::min(duration, (n + 1) * frameTicks))))
                    return abandon(*failed);

                if (progress && !progress(double(n + 1) / double(totalFrames)))
                    return abandon(QString()); // cancelled
            }
        }
    }
    if (!writer->finish())
        return abandon(coreText(writer->lastError()));
    result.ok = true;
    return result;
}
