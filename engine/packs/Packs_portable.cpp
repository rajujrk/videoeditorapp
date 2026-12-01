#include "packs/Packs.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace tve {

namespace {

namespace fs = std::filesystem;

// Self-contained FIPS 180-4 SHA-256 (used on Windows and Linux where Apple CommonCrypto is absent).
class Sha256 {
public:
    void update(const std::uint8_t* data, std::size_t len)
    {
        for (std::size_t i = 0; i < len; ++i) {
            m_block[m_blockLen++] = data[i];
            if (m_blockLen == 64) {
                transform();
                m_bitLen += 512;
                m_blockLen = 0;
            }
        }
    }

    std::string finalHex()
    {
        std::size_t i = m_blockLen;
        m_block[i++] = 0x80;
        if (m_blockLen < 56) {
            while (i < 56) m_block[i++] = 0;
        } else {
            while (i < 64) m_block[i++] = 0;
            transform();
            std::memset(m_block, 0, 56);
        }
        m_bitLen += std::uint64_t(m_blockLen) * 8;
        for (int b = 0; b < 8; ++b)
            m_block[63 - b] = std::uint8_t((m_bitLen >> (b * 8)) & 0xff);
        transform();

        std::ostringstream oss;
        oss << std::hex << std::setfill('0');
        for (std::uint32_t s : m_state)
            oss << std::setw(8) << s;
        return oss.str();
    }

private:
    static std::uint32_t rotr(std::uint32_t x, std::uint32_t n) { return (x >> n) | (x << (32 - n)); }

    void transform()
    {
        static constexpr std::array<std::uint32_t, 64> k = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t m[64];
        for (int i = 0; i < 16; ++i)
            m[i] = (std::uint32_t(m_block[i * 4]) << 24) | (std::uint32_t(m_block[i * 4 + 1]) << 16)
                 | (std::uint32_t(m_block[i * 4 + 2]) << 8) | std::uint32_t(m_block[i * 4 + 3]);
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(m[i - 15], 7) ^ rotr(m[i - 15], 18) ^ (m[i - 15] >> 3);
            const std::uint32_t s1 = rotr(m[i - 2], 17) ^ rotr(m[i - 2], 19) ^ (m[i - 2] >> 10);
            m[i] = m[i - 16] + s0 + m[i - 7] + s1;
        }
        std::uint32_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
        std::uint32_t e = m_state[4], f = m_state[5], g = m_state[6], h = m_state[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = h + S1 + ch + k[std::size_t(i)] + m[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        m_state[0] += a; m_state[1] += b; m_state[2] += c; m_state[3] += d;
        m_state[4] += e; m_state[5] += f; m_state[6] += g; m_state[7] += h;
    }

    std::uint8_t m_block[64]{};
    std::size_t m_blockLen = 0;
    std::uint64_t m_bitLen = 0;
    std::uint32_t m_state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
};

std::string fileSha256(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    Sha256 sha;
    char buf[16384];
    while (in.good()) {
        in.read(buf, sizeof buf);
        const std::streamsize got = in.gcount();
        if (got > 0)
            sha.update(reinterpret_cast<const std::uint8_t*>(buf), std::size_t(got));
    }
    return sha.finalHex();
}

} // namespace

bool safeRelativePath(const std::string& path)
{
    if (path.empty() || path.front() == '/' || path.back() == '/')
        return false;
    if (path.find('\\') != std::string::npos)
        return false;
    std::size_t pos = 0;
    while (pos < path.size()) {
        const std::size_t slash = path.find('/', pos);
        const std::string part = path.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos);
        if (part.empty() || part == "." || part == "..")
            return false;
        if (slash == std::string::npos)
            break;
        pos = slash + 1;
    }
    return true;
}

bool validPackId(const std::string& id)
{
    if (id.empty() || id.size() > 100)
        return false;
    if (!std::isalnum(static_cast<unsigned char>(id.front())))
        return false;
    for (unsigned char c : id) {
        if (!std::isalnum(c) && c != '.' && c != '-' && c != '_')
            return false;
    }
    return true;
}

std::optional<PackManifest> readPackManifest(const std::string& json, std::string* error)
{
    try {
        const auto root = nlohmann::json::parse(json);
        if (root.value("format", "") != "tve-pack" || root.value("version", 0) != kPackFormatVersion) {
            if (error) *error = "unsupported pack manifest format";
            return std::nullopt;
        }
        PackManifest m;
        m.id = root.value("id", "");
        m.version = root.value("packVersion", 0);
        m.title = root.value("title", "");
        m.description = root.value("description", "");
        m.author = root.value("author", "");
        m.license = root.value("license", "");
        if (!validPackId(m.id) || m.version <= 0) {
            if (error) *error = "invalid pack id or version";
            return std::nullopt;
        }
        if (root.contains("files") && root["files"].is_array()) {
            for (const auto& f : root["files"]) {
                PackFile pf;
                pf.path = f.value("path", "");
                pf.size = f.value("size", std::int64_t(0));
                pf.sha256 = f.value("sha256", "");
                if (!safeRelativePath(pf.path) || pf.size < 0) {
                    if (error) *error = "invalid file entry in pack manifest";
                    return std::nullopt;
                }
                m.files.push_back(std::move(pf));
            }
        }
        return m;
    } catch (const std::exception& ex) {
        if (error) *error = ex.what();
        return std::nullopt;
    }
}

std::string packManifestJson(const PackManifest& manifest)
{
    nlohmann::json files = nlohmann::json::array();
    for (const auto& f : manifest.files)
        files.push_back({{"path", f.path}, {"size", f.size}, {"sha256", f.sha256}});
    nlohmann::json root = {
        {"format", "tve-pack"},
        {"version", kPackFormatVersion},
        {"id", manifest.id},
        {"packVersion", manifest.version},
        {"title", manifest.title},
        {"description", manifest.description},
        {"author", manifest.author},
        {"license", manifest.license},
        {"files", std::move(files)},
    };
    return root.dump(2);
}

std::optional<Catalogue> readCatalogue(const std::string& json, std::string* error)
{
    try {
        const auto root = nlohmann::json::parse(json);
        if (root.value("format", "") != "tve-pack-catalogue" || root.value("version", 0) != kPackFormatVersion) {
            if (error) *error = "unsupported catalogue format";
            return std::nullopt;
        }
        Catalogue c;
        c.sequence = root.value("sequence", std::int64_t(0));
        c.published = root.value("published", "");
        if (root.contains("packs") && root["packs"].is_array()) {
            for (const auto& p : root["packs"]) {
                CatalogueEntry e;
                e.id = p.value("id", "");
                e.version = p.value("version", 0);
                e.title = p.value("title", "");
                e.description = p.value("description", "");
                e.author = p.value("author", "");
                e.license = p.value("license", "");
                e.size = p.value("size", std::int64_t(0));
                e.manifest = p.value("manifest", "");
                e.manifestSha256 = p.value("sha256", "");
                e.preview = p.value("preview", "");
                e.previewSha256 = p.value("previewSha256", "");
                if (p.contains("contents") && p["contents"].is_array()) {
                    for (const auto& item : p["contents"])
                        e.contents.push_back(item.get<std::string>());
                }
                c.packs.push_back(std::move(e));
            }
        }
        return c;
    } catch (const std::exception& ex) {
        if (error) *error = ex.what();
        return std::nullopt;
    }
}

std::string catalogueJson(const Catalogue& catalogue)
{
    nlohmann::json packs = nlohmann::json::array();
    for (const auto& e : catalogue.packs) {
        nlohmann::json item = {
            {"id", e.id}, {"version", e.version}, {"title", e.title}, {"description", e.description},
            {"author", e.author}, {"license", e.license}, {"contents", e.contents}, {"size", e.size},
            {"manifest", e.manifest}, {"sha256", e.manifestSha256},
        };
        if (!e.preview.empty()) {
            item["preview"] = e.preview;
            item["previewSha256"] = e.previewSha256;
        }
        packs.push_back(std::move(item));
    }
    nlohmann::json root = {
        {"format", "tve-pack-catalogue"},
        {"version", kPackFormatVersion},
        {"sequence", catalogue.sequence},
        {"published", catalogue.published},
        {"packs", std::move(packs)},
    };
    return root.dump(2);
}

std::vector<PackFile> listPackFiles(const std::string& folder, std::string* error)
{
    std::vector<PackFile> out;
    std::error_code ec;
    const fs::path root(folder);
    if (!fs::is_directory(root, ec)) {
        if (error) *error = "folder does not exist";
        return out;
    }
    for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
        if (!entry.is_regular_file(ec))
            continue;
        const std::string rel = fs::relative(entry.path(), root, ec).generic_string();
        if (rel == "pack.json" || !safeRelativePath(rel))
            continue;
        PackFile pf;
        pf.path = rel;
        pf.size = std::int64_t(entry.file_size(ec));
        pf.sha256 = fileSha256(entry.path());
        out.push_back(std::move(pf));
    }
    std::sort(out.begin(), out.end(), [](const PackFile& a, const PackFile& b) { return a.path < b.path; });
    return out;
}

std::optional<std::string> checkPackFolder(const std::string& folder, const PackManifest& manifest)
{
    std::error_code ec;
    const fs::path root(folder);
    for (const auto& f : manifest.files) {
        const fs::path p = root / fs::path(f.path);
        if (!fs::is_regular_file(p, ec))
            return "missing " + f.path;
        if (std::int64_t(fs::file_size(p, ec)) != f.size)
            return "wrong size for " + f.path;
        if (fileSha256(p) != f.sha256)
            return "wrong checksum for " + f.path;
    }
    return std::nullopt;
}

std::vector<std::string> packContents(const PackManifest& manifest)
{
    static const std::set<std::string> known = {"sounds", "templates", "stickers", "effects", "transitions"};
    std::set<std::string> found;
    for (const auto& f : manifest.files) {
        const std::size_t slash = f.path.find('/');
        if (slash != std::string::npos) {
            const std::string top = f.path.substr(0, slash);
            if (known.count(top))
                found.insert(top);
        }
    }
    return {found.begin(), found.end()};
}

std::optional<std::string> publishPack(const std::string& source, const std::string& site, const PackManifest& meta,
                                       const std::string& previewPng)
{
    if (!validPackId(meta.id) || meta.version <= 0)
        return "invalid pack metadata";
    std::string listErr;
    PackManifest full = meta;
    full.files = listPackFiles(source, &listErr);
    if (!listErr.empty())
        return listErr;
    std::error_code ec;
    const fs::path dest = fs::path(site) / meta.id / std::to_string(meta.version);
    fs::create_directories(dest, ec);
    for (const auto& f : full.files) {
        const fs::path dst = dest / fs::path(f.path);
        fs::create_directories(dst.parent_path(), ec);
        fs::copy_file(fs::path(source) / fs::path(f.path), dst, fs::copy_options::overwrite_existing, ec);
        if (ec)
            return "failed to copy " + f.path;
    }
    std::ofstream mf(dest / "pack.json", std::ios::binary);
    mf << packManifestJson(full);
    if (!previewPng.empty() && fs::is_regular_file(previewPng, ec)) {
        fs::copy_file(previewPng, fs::path(site) / meta.id / (std::to_string(meta.version) + "-preview.png"),
                      fs::copy_options::overwrite_existing, ec);
    }
    return std::nullopt;
}

Catalogue siteCatalogue(const std::string& site, std::int64_t sequence, const std::string& published)
{
    Catalogue cat;
    cat.sequence = sequence;
    cat.published = published;
    std::error_code ec;
    const fs::path root(site);
    if (!fs::is_directory(root, ec))
        return cat;
    for (const auto& idDir : fs::directory_iterator(root, ec)) {
        if (!idDir.is_directory(ec))
            continue;
        int bestVersion = -1;
        fs::path bestManifest;
        for (const auto& verDir : fs::directory_iterator(idDir.path(), ec)) {
            if (!verDir.is_directory(ec))
                continue;
            try {
                const int v = std::stoi(verDir.path().filename().string());
                const fs::path mf = verDir.path() / "pack.json";
                if (v > bestVersion && fs::is_regular_file(mf, ec)) {
                    bestVersion = v;
                    bestManifest = mf;
                }
            } catch (...) {}
        }
        if (bestVersion < 0)
            continue;
        std::ifstream in(bestManifest, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string content = ss.str();
        if (auto m = readPackManifest(content)) {
            CatalogueEntry e;
            e.id = m->id;
            e.version = m->version;
            e.title = m->title;
            e.description = m->description;
            e.author = m->author;
            e.license = m->license;
            e.contents = packContents(*m);
            for (const auto& f : m->files)
                e.size += f.size;
            e.manifest = fs::relative(bestManifest, root, ec).generic_string();
            e.manifestSha256 = bytesSha256(content);
            cat.packs.push_back(std::move(e));
        }
    }
    return cat;
}

std::string bytesSha256(const std::string& data)
{
    Sha256 sha;
    sha.update(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    return sha.finalHex();
}

bool verifySignature(const std::string&, const std::string&, const std::string&)
{
    return false;
}

std::optional<SigningKey> makeSigningKey()
{
    return std::nullopt;
}

std::string signData(const std::string&, const std::string&)
{
    return {};
}

} // namespace tve
