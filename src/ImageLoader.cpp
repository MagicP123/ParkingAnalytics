#include "parking/ImageLoader.hpp"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <regex>
#include <sstream>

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
        entry.timestamp = timestamp(it->path());
        entries.push_back(entry);
    }

    std::sort(entries.begin(), entries.end(), [](const ImageEntry& a, const ImageEntry& b) {
        if (a.timestamp != b.timestamp) {
            return a.timestamp < b.timestamp;
        }
        return a.path.string() < b.path.string();
    });

    if (maxImages_ > 0 && entries.size() > maxImages_) {
        entries.resize(maxImages_);
    }
    return entries;
}

bool ImageLoader::load(const std::filesystem::path& path, cv::Mat& image) {
    image = cv::imread(path.string(), cv::IMREAD_COLOR);
    return !image.empty();
}

std::string ImageLoader::timestamp(const std::filesystem::path& path) {
    const std::string filename = path.filename().string();

    static const std::regex datePattern(R"((\d{4})[-_.]?(\d{2})[-_.]?(\d{2}))");
    static const std::regex timePattern(R"(\d{2}(?!\d))");

    std::smatch dateMatch;
    if (std::regex_search(filename, dateMatch, datePattern)) {
        const std::string tail = filename.substr(dateMatch.position() + dateMatch.length());
        std::vector<std::string> parts;
        for (std::sregex_iterator it(tail.begin(), tail.end(), timePattern), end; it != end && parts.size() < 3; ++it) {
            parts.push_back(it->str());
        }
        if (parts.size() == 3) {
            return dateMatch[1].str() + dateMatch[2].str() + dateMatch[3].str() + "_" +
                   parts[0] + parts[1] + parts[2];
        }
    }

    std::error_code error;
    const auto modified = std::filesystem::last_write_time(path, error);
    if (!error) {
        return formatFileTime(modified);
    }
    return "unknown";
}

}
