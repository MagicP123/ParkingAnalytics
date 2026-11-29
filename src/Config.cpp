#include "parking/Config.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace parking {
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string readString(const YAML::Node& node, const std::string& key, const std::string& fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        return node[key].as<std::string>();
    }
    return fallback;
}

double readDouble(const YAML::Node& node, const std::string& key, double fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        return node[key].as<double>();
    }
    return fallback;
}

int readInt(const YAML::Node& node, const std::string& key, int fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        return node[key].as<int>();
    }
    return fallback;
}

bool readBool(const YAML::Node& node, const std::string& key, bool fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        return node[key].as<bool>();
    }
    return fallback;
}

std::filesystem::path resolvePath(const std::filesystem::path& root, const std::string& value) {
    std::filesystem::path path(value);
    if (path.is_absolute()) {
        return path;
    }
    return (root / path).lexically_normal();
}

std::vector<int> readClasses(const YAML::Node& node) {
    std::vector<int> classes;
    if (node && node.IsSequence()) {
        for (const auto& item : node) {
            classes.push_back(item.as<int>());
        }
    }
    if (classes.empty()) {
        classes = {2, 3, 5, 7};
    }
    return classes;
}

std::vector<Zone> readZones(const YAML::Node& node) {
    std::vector<Zone> zones;
    if (!node || !node.IsSequence()) {
        return zones;
    }

    for (const auto& item : node) {
        Zone zone;
        zone.name = readString(item, "name", "zone_" + std::to_string(zones.size() + 1));
        ZoneType type = ZoneType::Parking;
        ZoneManager::parseType(readString(item, "type", "parking"), type);
        zone.type = type;
        zone.enabled = readBool(item, "enabled", true);

        if (item["points"] && item["points"].IsSequence()) {
            for (const auto& point : item["points"]) {
                if (point.IsSequence() && point.size() >= 2) {
                    zone.points.emplace_back(point[0].as<float>(), point[1].as<float>());
                }
            }
        }
        zones.push_back(zone);
    }
    return zones;
}

YAML::Node zonesToNode(const std::vector<Zone>& zones) {
    YAML::Node node(YAML::NodeType::Sequence);
    for (const auto& zone : zones) {
        YAML::Node item;
        item["name"] = zone.name;
        item["type"] = ZoneManager::typeToString(zone.type);
        item["enabled"] = zone.enabled;
        YAML::Node points(YAML::NodeType::Sequence);
        for (const auto& point : zone.points) {
            YAML::Node pair(YAML::NodeType::Sequence);
            pair.push_back(point.x);
            pair.push_back(point.y);
            points.push_back(pair);
        }
        item["points"] = points;
        node.push_back(item);
    }
    return node;
}

}

AppConfig Config::load(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        throw std::runtime_error("Config file not found: " + path.string());
    }

    YAML::Node root = YAML::LoadFile(path.string());
    AppConfig config;
    config.configPath = path;
    config.rootDir = path.parent_path().filename() == "config"
                         ? path.parent_path().parent_path()
                         : path.parent_path();

    const YAML::Node paths = root["paths"];
    config.detector.modelPath = resolvePath(config.rootDir, readString(paths, "model", "models/yolov8.onnx"));
    config.imagesDir = resolvePath(config.rootDir, readString(paths, "images", "data/input"));
    config.outputDir = resolvePath(config.rootDir, readString(paths, "output", "data/output"));

    const YAML::Node detector = root["detector"];
    config.detector.confidence = static_cast<float>(readDouble(detector, "confidence", 0.25));
    config.detector.imgsz = readInt(detector, "imgsz", 640);
    config.detector.iou = static_cast<float>(readDouble(detector, "iou", 0.45));
    config.detector.device = lower(readString(detector, "device", "cpu"));
    config.detector.classes = readClasses(detector["classes"]);
    config.detector.mode = lower(readString(detector, "mode", "whole"));
    if (config.detector.mode != "whole" && config.detector.mode != "tiling") {
        throw std::runtime_error("Detector mode must be whole or tiling, got: " + config.detector.mode);
    }

    const YAML::Node tiling = detector["tiling"];
    config.detector.tiling.rows = std::max(1, readInt(tiling, "rows", 2));
    config.detector.tiling.cols = std::max(1, readInt(tiling, "cols", 2));
    config.detector.tiling.overlap = std::clamp(readDouble(tiling, "overlap", 0.25), 0.0, 0.75);
    config.detector.tiling.mergeIou = std::clamp(readDouble(tiling, "merge_iou", 0.70), 0.5, 0.99);

    const YAML::Node preview = root["preview"];
    config.preview.enabled = readBool(preview, "enabled", true);
    config.preview.everyN = std::max(1, readInt(preview, "every_n", 5));

    const YAML::Node processing = root["processing"];
    config.maxImages = static_cast<std::size_t>(std::max(0, readInt(processing, "max_images", 0)));

    config.zones = readZones(root["zones"]);
    return config;
}

void Config::saveZones(const std::filesystem::path& path, const std::vector<Zone>& zones) {
    YAML::Node root = std::filesystem::exists(path) ? YAML::LoadFile(path.string()) : YAML::Node();
    root["zones"] = zonesToNode(zones);

    YAML::Emitter emitter;
    emitter.SetFloatPrecision(6);
    emitter << root;

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        throw std::runtime_error("Cannot write config file: " + path.string());
    }
    file << emitter.c_str();
}

}
