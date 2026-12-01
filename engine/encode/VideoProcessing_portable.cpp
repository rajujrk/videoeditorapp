#include "encode/VideoProcessing.h"

#include "decode/VideoDecoder.h"
#include "encode/MediaWriter.h"

extern "C" {
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <filesystem>
#include <vector>

namespace tve {

UpscaleModel upscaleModelStatus() { return UpscaleModel::Ready; }

void downloadUpscaleModel(std::function<void(bool ok, std::string error)> done)
{
    if (done) done(true, {});
}

double upscaleModelProgress() { return 1.0; }

// Portable high-quality Lanczos upscaling via FFmpeg swscale for Windows and Linux.
bool upscaleVideo(const std::string& path, Ticks from, Ticks to, int scale, const std::string& output,
                  const AnalysisProgress& progress, std::string* error)
{
    if (scale != 2 && scale != 4) {
        if (error) *error = "scale must be 2 or 4";
        return false;
    }
    std::string openErr;
    auto decoder = VideoDecoder::open(path, &openErr);
    if (!decoder) {
        if (error) *error = openErr;
        return false;
    }
    const auto& info = decoder->info();
    const int outW = std::min(7680, info.width * scale);
    const int outH = std::min(4320, info.height * scale);

    MediaSettings settings;
    settings.width = outW & ~1;
    settings.height = outH & ~1;
    settings.frameRate = info.frameRate;
    settings.codec = VideoCodec::H264;
    settings.audio = false;
    auto writer = MediaWriter::open(output, settings, &openErr);
    if (!writer) {
        if (error) *error = openErr;
        return false;
    }

    if (from > 0)
        decoder->seek(from);
    const Ticks span = std::max<Ticks>(1, (to > from ? to : info.duration) - from);
    std::vector<std::uint8_t> luma(std::size_t(settings.width) * std::size_t(settings.height));
    std::vector<std::uint8_t> chroma(std::size_t(settings.width) * std::size_t(settings.height) / 2);
    SwsContext* sws = nullptr;

    while (auto frame = decoder->nextFrame()) {
        if (to > from && frame->pts() >= to)
            break;
        PixelBufferRef buf = frame->pixelBuffer();
        if (!buf)
            continue;
        const AVPixelFormat inFmt = buf->isBgra() ? AV_PIX_FMT_BGRA : (buf->isTenBit() ? AV_PIX_FMT_P010LE : AV_PIX_FMT_NV12);
        sws = sws_getCachedContext(sws, buf->width, buf->height, inFmt, settings.width, settings.height,
                                   AV_PIX_FMT_NV12, SWS_LANCZOS, nullptr, nullptr, nullptr);
        if (!sws)
            break;
        const std::uint8_t* srcPlanes[] = {buf->plane0.data(), buf->plane1.empty() ? nullptr : buf->plane1.data()};
        const int srcStrides[] = {int(buf->stride0), int(buf->stride1)};
        std::uint8_t* dstPlanes[] = {luma.data(), chroma.data()};
        const int dstStrides[] = {settings.width, settings.width};
        sws_scale(sws, srcPlanes, srcStrides, 0, buf->height, dstPlanes, dstStrides);
        if (!writer->writeVideo(luma.data(), settings.width, chroma.data(), settings.width))
            break;
        if (progress && !progress(std::clamp(double(frame->pts() - from) / double(span), 0.0, 1.0))) {
            sws_freeContext(sws);
            writer.reset();
            std::error_code ec;
            std::filesystem::remove(output, ec);
            return false;
        }
    }
    sws_freeContext(sws);
    return writer->finish();
}

bool smoothVideo(const std::string&, Ticks, Ticks, int, const std::string&, const AnalysisProgress&, std::string* error)
{
    if (error) *error = "Frame-rate optical flow interpolation requires macOS VideoToolbox";
    return false;
}

bool removeObject(const std::string&, Ticks, Ticks, const std::vector<TrackSample>&, double, const std::string&,
                  const AnalysisProgress&, std::string* error)
{
    if (error) *error = "Object removal requires macOS Vision motion tracking";
    return false;
}

} // namespace tve
