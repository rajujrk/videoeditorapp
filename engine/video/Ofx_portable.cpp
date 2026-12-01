#include "video/OfxFrames.h"
#include "video/OfxHost.h"

#include "playback/TimelinePlayback.h"

#include <nlohmann/json.hpp>

namespace tve {

std::vector<OfxPluginInfo> listOfxPlugins() { return {}; }
std::optional<OfxPluginInfo> findOfxPlugin(const std::string&) { return std::nullopt; }

std::string describeOfxBundle(const std::string&)
{
    return nlohmann::json({{"error", "OpenFX bundle loading is currently enabled on macOS"}}).dump();
}

std::unique_ptr<OfxEffect> OfxEffect::open(const std::string&, std::string* error)
{
    if (error)
        *error = "OpenFX video plug-in hosting is currently enabled on macOS";
    return nullptr;
}

OfxFrames::OfxFrames() = default;
OfxFrames::~OfxFrames() = default;

void OfxFrames::apply(VideoLayer&) {}
void OfxFrames::keepOnly(const std::set<Id>&) {}

DecodedFrame OfxFrames::process(Id, const DecodedFrame& frame, std::vector<ClipEffect>&, double)
{
    return frame;
}

bool OfxFrames::toRgba(PixelBufferRef, int, int) { return false; }

} // namespace tve
