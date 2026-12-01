#include "audio/plugins/PluginFormats.h"

#include <nlohmann/json.hpp>

#include <public.sdk/source/vst/hosting/hostclasses.h>
#include <public.sdk/source/vst/hosting/module.h>
#include <public.sdk/source/vst/hosting/plugprovider.h>
#include <public.sdk/source/vst/hosting/processdata.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace tve::plugins {

std::unique_ptr<AudioPlugin> openAudioUnit(const std::string&, std::string* error)
{
    if (error)
        *error = "Audio Units are only available on macOS; use VST3 plug-ins on Windows and Linux";
    return nullptr;
}

std::string runPluginScanner(const std::vector<std::string>&, std::string* problem)
{
    if (problem)
        *problem = "out-of-process scanner not yet configured on this platform";
    return {};
}

std::string describeVst3Bundle(const std::string& bundle)
{
    std::string err;
    auto mod = VST3::Hosting::Module::create(bundle, err);
    if (!mod)
        return nlohmann::json({{"error", err.empty() ? "cannot load VST3 module" : err}}).dump();

    nlohmann::json list = nlohmann::json::array();
    const auto& factory = mod->getFactory();
    for (const auto& info : factory.classInfos()) {
        if (info.category() != kVstAudioEffectClass)
            continue;
        list.push_back({
            {"id", "vst3:" + info.ID().toString()},
            {"name", info.name()},
            {"vendor", info.vendor()},
            {"version", info.version()},
        });
    }
    return nlohmann::json({{"plugins", std::move(list)}}).dump();
}

std::vector<PluginDescription> listVst3()
{
    std::vector<PluginDescription> out;
    namespace fs = std::filesystem;
    std::vector<fs::path> roots;
    if (const char* env = std::getenv("TVE_VST3_PATH")) {
        std::string s(env);
#ifdef _WIN32
        const char sep = ';';
#else
        const char sep = ':';
#endif
        std::size_t pos = 0;
        while (pos < s.size()) {
            const std::size_t next = s.find(sep, pos);
            roots.emplace_back(s.substr(pos, next == std::string::npos ? std::string::npos : next - pos));
            if (next == std::string::npos) break;
            pos = next + 1;
        }
    }
#ifdef _WIN32
    roots.emplace_back("C:/Program Files/Common Files/VST3");
#else
    if (const char* home = std::getenv("HOME"))
        roots.emplace_back(fs::path(home) / ".vst3");
    roots.emplace_back("/usr/lib/vst3");
    roots.emplace_back("/usr/local/lib/vst3");
#endif
    std::error_code ec;
    for (const auto& root : roots) {
        if (!fs::is_directory(root, ec))
            continue;
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (entry.path().extension() != ".vst3")
                continue;
            const std::string descJson = describeVst3Bundle(entry.path().string());
            try {
                const auto j = nlohmann::json::parse(descJson);
                if (j.contains("plugins") && j["plugins"].is_array()) {
                    for (const auto& p : j["plugins"]) {
                        PluginDescription d;
                        d.id = p.value("id", "");
                        d.format = "vst3";
                        d.name = p.value("name", "");
                        d.vendor = p.value("vendor", "");
                        d.version = p.value("version", "");
                        d.path = entry.path().string();
                        if (!d.id.empty())
                            out.push_back(std::move(d));
                    }
                }
            } catch (...) {}
        }
    }
    return out;
}

std::unique_ptr<AudioPlugin> openVst3(const std::string&, std::string* error)
{
    if (error)
        *error = "VST3 live audio processing host is being ported to Windows/Linux";
    return nullptr;
}

} // namespace tve::plugins
