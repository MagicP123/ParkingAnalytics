#include "parking/ImageLoader.hpp"

#include "parking/TimeUtils.hpp"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace parking {
namespace {

bool isImageExtension(const std::string& extension) {
    std::string value = extension;
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value == ".jpg" || value == ".jpeg" || value == ".png";
}

std::string formatFileTime(std::filesystem::file_time_type time) {
    constexpr auto epochOffset = std::chrono::seconds(6437664000);
    const std::chrono::system_clock::time_point systemTime(time.time_since_epoch() + epochOffset);
    const std::time_t raw = std::chrono::system_clock::to_time_t(systemTime);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &raw);
#else
    localtime_r(&raw, &local);
#endif
    std::ostringstream out;
    out << std::put_time(&local, "%Y%m%d_%H%M%S");
    return out.str();
}

}

ImageLoader::ImageLoader(std::filesystem::path directory, std::size_t maxImages)
    : directory_(std::move(directory)), maxImages_(maxImages) {
}

std::vector<ImageEntry> ImageLoader::list() const {
    std::vector<ImageEntry> entries;
    if (!std::filesystem::exists(directory_)) {
        return entries;
    }

    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::recursive_directory_iterator it(directory_, options), end; it != end; ++it) {
        if (!it->is_regular_file()) {
            continue;
        }
        if (!isImageExtension(it->path().extension().string())) {
            continue;
        }

        ImageEntry entry;
        entry.path = it->path();
        entry.filename = it->path().filename().string();
        if (const auto capture = parseCaptureTime(entry.filename)) {
            entry.captureTime = *capture;
            entry.timestamp = formatCompact(*capture);
        } else {
            entry.timestamp = timestamp(it->path());
            if (const auto fallback = parseTimestampText(entry.timestamp)) {
                entry.captureTime = *fallback;
            }
        }
        entries.push_back(entry);
    }

    std::sort(entries.begin(), entries.end(), [](const ImageEntry& a, const ImageEntry& b) {
        if (a.captureTime != b.captureTime) {
            return a.captureTime < b.captureTime;
        }
        if (a.timestamp != b.timestamp) {
            return a.timestamp < b.timestamp;
        }
        return a.path.u8string() < b.path.u8string();
    });

    if (maxImages_ > 0 && entries.size() > maxImages_) {
        entries.resize(maxImages_);
    }
    return entries;
}

bool ImageLoader::load(const std::filesystem::path& path, cv::Mat& image) {
    image.release();
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    const std::vector<uchar> bytes((std::istreambuf_iterator<char>(input)),
                                   std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        return false;
    }
    try {
        image = cv::imdecode(bytes, cv::IMREAD_COLOR);
    } catch (const cv::Exception&) {
        image.release();
        return false;
    }
    return !image.empty();
}

std::string ImageLoader::timestamp(const std::filesystem::path& path) {
    const std::string filename = path.filename().string();
    if (const auto capture = parseCaptureTime(filename)) {
        return formatCompact(*capture);
    }

    std::error_code error;
    const auto modified = std::filesystem::last_write_time(path, error);
    if (!error) {
        return formatFileTime(modified);
    }
    return "unknown";
}

}
