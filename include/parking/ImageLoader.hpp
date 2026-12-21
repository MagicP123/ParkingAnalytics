#ifndef PARKING_IMAGE_LOADER_HPP
#define PARKING_IMAGE_LOADER_HPP

#include <opencv2/core.hpp>

#include <cstddef>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace parking {

struct ImageEntry {
    std::filesystem::path path;
    std::string filename;
    std::string timestamp;
    std::time_t captureTime = 0;
};

class ImageLoader {
public:
    ImageLoader(std::filesystem::path directory, std::size_t maxImages = 0);

    std::vector<ImageEntry> list() const;

    static bool load(const std::filesystem::path& path, cv::Mat& image);
    static std::string timestamp(const std::filesystem::path& path);

private:
    std::filesystem::path directory_;
    std::size_t maxImages_;
};

}

#endif
