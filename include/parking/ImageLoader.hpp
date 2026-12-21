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
    // Path relative to the scanned input directory. Used to preserve the input
    // layout when writing marked images: loose files stay at the output root,
    // files from a folder go into "<folder>_marked/...".
    std::filesystem::path relativePath;
    std::string filename;
    std::string timestamp;
    std::time_t captureTime = 0;
};

// Maps an image path relative to the input root to the relative path of its
// marked JPEG copy:
//   photo.jpg                -> photo_marked.jpg
//   folder/photo.jpg         -> folder_marked/photo_marked.jpg
//   folder/sub/photo.png     -> folder_marked/sub/photo_marked.jpg
std::filesystem::path markedOutputRelativePath(const std::filesystem::path& relativeInputPath);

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
