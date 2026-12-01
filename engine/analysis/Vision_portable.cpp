#include "analysis/ContentVision.h"
#include "analysis/DepthVision.h"
#include "analysis/PeopleVision.h"
#include "analysis/Tracking.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace tve {

// --- PeopleVision (portable fallback on Windows/Linux where Apple Vision is unavailable) ---

PersonMatte segmentPeople(PixelBufferRef, SegmentationQuality) { return {}; }
PersonMatte segmentSubject(PixelBufferRef, const FaceBox&) { return {}; }
std::vector<FaceBox> detectFaces(PixelBufferRef) { return {}; }
std::vector<FaceParts> detectFaceParts(PixelBufferRef) { return {}; }

BeautyMask beautyMask(const std::vector<FaceParts>&, int width, int height)
{
    if (width <= 0 || height <= 0)
        return {};
    BeautyMask mask;
    mask.width = width;
    mask.height = height;
    mask.pixels.assign(std::size_t(width) * std::size_t(height) * 2, 0);
    return mask;
}

std::optional<FaceBox> findSubjectIn(PixelBufferRef) { return std::nullopt; }

std::optional<std::vector<FaceFrame>> findFaces(const std::string&, const AnalysisProgress&, std::string* error)
{
    if (error)
        *error = "Face detection requires Apple Vision on macOS";
    return std::nullopt;
}

std::optional<std::vector<SubjectSample>> findSubject(const std::string&, const AnalysisProgress&, std::string* error)
{
    if (error)
        *error = "Auto reframe subject tracking requires Apple Vision on macOS";
    return std::nullopt;
}

std::optional<std::vector<FaceFrame>> loadFaces(const AnalysisCache&, const std::string&) { return std::nullopt; }
bool saveFaces(const AnalysisCache&, const std::string&, const std::vector<FaceFrame>&) { return false; }
std::optional<std::vector<SubjectSample>> loadSubject(const AnalysisCache&, const std::string&) { return std::nullopt; }
bool saveSubject(const AnalysisCache&, const std::string&, const std::vector<SubjectSample>&) { return false; }

// --- ContentVision ---

ContentFrame describeFrame(PixelBufferRef, Ticks time)
{
    ContentFrame f;
    f.time = time;
    return f;
}

std::optional<ContentFrame> describeImage(const std::string&, std::string* error)
{
    if (error)
        *error = "Visual smart search requires Apple Vision on macOS";
    return std::nullopt;
}

std::optional<ContentIndex> analyzeContent(const std::string&, bool, const AnalysisProgress&, std::string* error)
{
    if (error)
        *error = "Visual smart search requires Apple Vision on macOS";
    return std::nullopt;
}

std::optional<ContentIndex> loadContent(const AnalysisCache&, const std::string&) { return std::nullopt; }
bool saveContent(const AnalysisCache&, const std::string&, const ContentIndex&) { return false; }

// --- DepthVision ---

std::uint8_t DepthMap::at(double u, double v) const
{
    if (width <= 0 || height <= 0 || pixels.empty())
        return 0;
    const int cx = std::clamp(int(std::lround(u * (width - 1))), 0, width - 1);
    const int cy = std::clamp(int(std::lround(v * (height - 1))), 0, height - 1);
    int sum = 0;
    int count = 0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int x = std::clamp(cx + dx, 0, width - 1);
            const int y = std::clamp(cy + dy, 0, height - 1);
            sum += pixels[std::size_t(y * width + x)];
            ++count;
        }
    }
    return std::uint8_t(count > 0 ? sum / count : 0);
}

std::uint8_t DepthMap::percentile(double fraction) const
{
    if (pixels.empty())
        return 0;
    std::vector<std::uint8_t> sorted = pixels;
    const std::size_t idx = std::min(sorted.size() - 1,
                                     std::size_t(std::clamp(fraction, 0.0, 1.0) * double(sorted.size() - 1)));
    std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(idx), sorted.end());
    return sorted[idx];
}

bool setDepthModel(const std::string& packagePath, std::string* error)
{
    if (packagePath.empty())
        return true;
    if (error)
        *error = "Core ML depth models are available on macOS";
    return false;
}

bool hasDepthModel() { return false; }
DepthMap estimateDepth(PixelBufferRef) { return {}; }

std::uint8_t focusNearness(const DepthMap& depth, const DepthOfField& settings, const std::vector<FaceBox>& faces)
{
    if (!depth)
        return 128;
    if (!settings.autofocus)
        return depth.at(settings.focusX, settings.focusY);
    if (!faces.empty()) {
        auto largest = std::max_element(faces.begin(), faces.end(), [](const FaceBox& a, const FaceBox& b) {
            return a.width * a.height < b.width * b.height;
        });
        return depth.at(largest->x + largest->width * 0.5, largest->y + largest->height * 0.5);
    }
    return depth.percentile(0.9);
}

// --- Tracking ---

std::optional<std::vector<TrackSample>> trackRegion(const std::string&, Ticks, Ticks, const TrackSample&, bool,
                                                    const AnalysisProgress&, std::string* error)
{
    if (error)
        *error = "Motion tracking requires Apple Vision on macOS";
    return std::nullopt;
}

std::optional<std::vector<TrackSample>> trackPlane(const std::string&, Ticks, Ticks, const Quad&,
                                                   const AnalysisProgress&, std::string* error)
{
    if (error)
        *error = "Planar tracking requires Apple Vision on macOS";
    return std::nullopt;
}

} // namespace tve
