#ifndef PARKING_CONFIG_HPP
#define PARKING_CONFIG_HPP

#include "parking/ZoneManager.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace parking {

struct TilingSettings {
    int rows = 1;
    int cols = 1;
    double overlap = 0.25;
    double mergeIou = 0.70;
};

struct DetectorSettings {
    std::filesystem::path modelPath;
    float confidence = 0.25f;
    int imgsz = 640;
    float iou = 0.45f;
    std::string device = "cpu";
    std::vector<int> classes = {2, 3, 5, 7};
    std::string mode = "whole";
    TilingSettings tiling;
};

struct PreviewSettings {
    bool enabled = true;
    int everyN = 5;
};

struct AppConfig {
    std::filesystem::path rootDir;
    std::filesystem::path configPath;
    std::filesystem::path imagesDir;
    std::filesystem::path outputDir;
    DetectorSettings detector;
    PreviewSettings preview;
    std::size_t maxImages = 0;
    std::vector<Zone> zones;
};

class Config {
public:
    static AppConfig load(const std::filesystem::path& path);
    static void saveZones(const std::filesystem::path& path, const std::vector<Zone>& zones);
};

}

#endif
