#include "encode/LivePhoto.h"

#include <iomanip>
#include <random>
#include <sstream>

namespace tve::livephoto {

std::string newIdentifier()
{
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<std::uint64_t> dist;
    const std::uint64_t a = dist(gen);
    const std::uint64_t b = dist(gen);
    std::ostringstream oss;
    oss << std::uppercase << std::hex << std::setfill('0')
        << std::setw(8) << ((a >> 32) & 0xffffffff) << '-'
        << std::setw(4) << ((a >> 16) & 0xffff) << '-'
        << std::setw(4) << ((a & 0x0fff) | 0x4000) << '-'
        << std::setw(4) << (((b >> 48) & 0x3fff) | 0x8000) << '-'
        << std::setw(12) << (b & 0xffffffffffffULL);
    return oss.str();
}

bool writeMovie(const std::string&, const std::string&, const std::string&, Ticks, std::string* error)
{
    if (error) *error = "Live Photo export is only available on macOS";
    return false;
}

bool writeStill(const std::string&, const std::uint8_t*, int, int, std::size_t, const std::string&, std::string* error)
{
    if (error) *error = "Live Photo export is only available on macOS";
    return false;
}

std::string movieIdentifier(const std::string&) { return {}; }
std::string stillIdentifier(const std::string&) { return {}; }
std::optional<Ticks> movieStillTime(const std::string&) { return std::nullopt; }
bool photosAcceptsPair(const std::string&, const std::string&, double) { return false; }

bool addToPhotos(const std::string&, const std::string&, std::string* error)
{
    if (error) *error = "Apple Photos integration is only available on macOS";
    return false;
}

} // namespace tve::livephoto
