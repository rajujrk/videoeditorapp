#include "imports/ImportSources.h"

#include "decode/ImageFile.h"
#include "decode/Thumbnail.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

namespace tve {

namespace {

namespace fs = std::filesystem;

std::string lowerExt(const fs::path& p)
{
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext;
}

std::string mediaKindFor(const fs::path& p)
{
    const std::string ext = lowerExt(p);
    if (ext == ".mp4" || ext == ".mov" || ext == ".mkv" || ext == ".webm" || ext == ".avi" || ext == ".m4v")
        return "video";
    if (ext == ".wav" || ext == ".mp3" || ext == ".m4a" || ext == ".aac" || ext == ".flac" || ext == ".ogg")
        return "audio";
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp" || ext == ".bmp" || ext == ".tif"
        || ext == ".tiff" || ext == ".gif" || ext == ".exr")
        return "photo";
    return {};
}

std::string userHomeDir()
{
#ifdef _WIN32
    if (const char* p = std::getenv("USERPROFILE"))
        return p;
#else
    if (const char* p = std::getenv("HOME"))
        return p;
#endif
    return {};
}

class FolderImportSource final : public ImportSource {
public:
    FolderImportSource(std::string root, bool copies) : m_root(std::move(root)), m_copies(copies) {}

    ImportAccess access() const override { return ImportAccess::Granted; }
    void requestAccess(std::function<void(bool)> done) override
    {
        if (done) done(true);
    }

    std::vector<ImportCollection> collections() override
    {
        std::vector<ImportCollection> out;
        std::error_code ec;
        if (m_root.empty() || !fs::is_directory(m_root, ec))
            return out;
        for (const auto& entry : fs::directory_iterator(m_root, ec)) {
            if (!entry.is_directory(ec))
                continue;
            int count = 0;
            for (const auto& f : fs::directory_iterator(entry.path(), ec)) {
                if (f.is_regular_file(ec) && !mediaKindFor(f.path()).empty())
                    ++count;
            }
            out.push_back({entry.path().string(), entry.path().filename().string(), count});
        }
        std::sort(out.begin(), out.end(),
                  [](const ImportCollection& a, const ImportCollection& b) { return a.title < b.title; });
        return out;
    }

    std::vector<ImportItem> items(const std::string& collectionId) override
    {
        std::vector<ImportItem> out;
        std::error_code ec;
        if (!fs::is_directory(collectionId, ec))
            return out;
        for (const auto& entry : fs::directory_iterator(collectionId, ec)) {
            if (!entry.is_regular_file(ec))
                continue;
            const std::string kind = mediaKindFor(entry.path());
            if (kind.empty())
                continue;
            ImportItem item;
            item.id = entry.path().string();
            item.title = entry.path().stem().string();
            item.detail = entry.path().filename().string();
            item.kind = kind;
            item.localPath = entry.path().string();
            out.push_back(std::move(item));
        }
        std::sort(out.begin(), out.end(),
                  [](const ImportItem& a, const ImportItem& b) { return a.title < b.title; });
        return out;
    }

    std::optional<ImportPicture> thumbnail(const std::string& itemId, int size) override
    {
        if (size <= 0)
            return std::nullopt;
        const std::string kind = mediaKindFor(itemId);
        if (kind == "video") {
            if (auto img = extractThumbnail(itemId, 0, size)) {
                ImportPicture pic;
                pic.width = img->width;
                pic.height = img->height;
                pic.rgba = std::move(img->pixels);
                return pic;
            }
        } else if (kind == "photo") {
            if (auto info = imagefile::probe(itemId)) {
                const int w = info->width >= info->height ? size : std::max(1, size * info->width / std::max(1, info->height));
                const int h = info->height > info->width ? size : std::max(1, size * info->height / std::max(1, info->width));
                ImportPicture pic;
                pic.width = w;
                pic.height = h;
                pic.rgba.resize(std::size_t(w) * std::size_t(h) * 4);
                if (imagefile::decodeInto(itemId, w, h, imagefile::Layout::Rgba, pic.rgba.data(), std::size_t(w) * 4))
                    return pic;
            }
        }
        return std::nullopt;
    }

    void fetch(const std::string& itemId, const std::string& folder,
               std::function<void(std::string, std::string)> done) override
    {
        if (!done)
            return;
        std::error_code ec;
        if (!fs::is_regular_file(itemId, ec)) {
            done({}, "file not found");
            return;
        }
        if (!m_copies) {
            done(itemId, {});
            return;
        }
        fs::create_directories(folder, ec);
        const std::string dest = freeFileName(folder, fs::path(itemId).filename().string());
        fs::copy_file(itemId, dest, fs::copy_options::overwrite_existing, ec);
        if (ec)
            done({}, ec.message());
        else
            done(dest, {});
    }

private:
    std::string m_root;
    bool m_copies = true;
};

} // namespace

std::string freeFileName(const std::string& folder, const std::string& name)
{
    const fs::path dir(folder);
    const fs::path base(name);
    const std::string stem = base.stem().string();
    const std::string ext = base.extension().string();
    std::error_code ec;
    fs::path candidate = dir / base;
    for (int i = 2; fs::exists(candidate, ec); ++i)
        candidate = dir / (stem + " " + std::to_string(i) + ext);
    return candidate.string();
}

std::unique_ptr<ImportSource> makeFolderSource(const std::string& root, bool copies)
{
    return std::make_unique<FolderImportSource>(root, copies);
}

std::unique_ptr<ImportSource> makePhotosSource()
{
    const std::string home = userHomeDir();
    return makeFolderSource(home.empty() ? std::string() : (fs::path(home) / "Pictures").string(), true);
}

std::unique_ptr<ImportSource> makeMusicSource()
{
    const std::string home = userHomeDir();
    return makeFolderSource(home.empty() ? std::string() : (fs::path(home) / "Music").string(), false);
}

std::unique_ptr<ImportSource> makeDeviceSource()
{
#ifdef _WIN32
    return makeFolderSource({}, true);
#else
    return makeFolderSource("/media", true);
#endif
}

} // namespace tve
