#include "parking/Pipeline.hpp"

#include "parking/ImageLoader.hpp"
#include "parking/OccupancyAnalyzer.hpp"
#include "parking/TrackTracker.hpp"
#include "parking/VehicleDetector.hpp"
#include "parking/Visualizer.hpp"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace parking {
namespace {

std::string csvCell(const std::string& value) {
    const bool quote = value.find_first_of(",\"\n\r") != std::string::npos;
    if (!quote) {
        return value;
    }
    std::string result = "\"";
    for (const char c : value) {
        if (c == '"') {
            result += "\"\"";
        } else {
            result += c;
        }
    }
    result += "\"";
    return result;
}

std::string jsonString(const std::string& value) {
    std::string result = "\"";
    for (const unsigned char c : value) {
        switch (c) {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\b': result += "\\b"; break;
            case '\f': result += "\\f"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:
                if (c < 0x20) {
                    std::ostringstream escaped;
                    escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                    result += escaped.str();
                } else {
                    result += static_cast<char>(c);
                }
        }
    }
    result += "\"";
    return result;
}

std::vector<std::string> parkingZoneNames(const std::vector<Zone>& zones) {
    std::vector<std::string> names;
    for (const auto& zone : zones) {
        if (zone.type == ZoneType::Parking && zone.enabled) {
            names.push_back(zone.name);
        }
    }
    return names;
}

std::string joinInts(const std::vector<int>& values) {
    std::ostringstream out;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index > 0) {
            out << ",";
        }
        out << values[index];
    }
    return out.str();
}

std::string makeRunId() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t raw = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &raw);
#else
    localtime_r(&raw, &local);
#endif
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::ostringstream out;
    out << std::put_time(&local, "%Y%m%d_%H%M%S") << "_"
        << std::setw(3) << std::setfill('0') << milliseconds;
    return out.str();
}

}

Pipeline::Pipeline(AppConfig config) : config_(std::move(config)) {
}

int Pipeline::run() {
    std::filesystem::create_directories(config_.outputDir);
    const std::filesystem::path previewDir = config_.outputDir / "preview";
    std::filesystem::create_directories(previewDir);

    std::ofstream logFile(config_.outputDir / "processing.log", std::ios::trunc);
    auto log = [&](const std::string& message) {
        std::cout << message << std::endl;
        if (logFile) {
            logFile << message << std::endl;
        }
    };

    const std::string runId = makeRunId();
    log("Run: " + runId);
    log("Config: " + std::filesystem::absolute(config_.configPath).lexically_normal().string());
    log("Zones: " + std::to_string(config_.zones.size()));
    for (const auto& zone : config_.zones) {
        log("  zone name=" + zone.name + " type=" + ZoneManager::typeToString(zone.type) +
            " enabled=" + (zone.enabled ? "true" : "false") +
            " points=" + std::to_string(zone.points.size()));
    }

    const DetectorSettings& detectorSettings = config_.detector;
    std::ostringstream detectorInfo;
    detectorInfo << "Detector: confidence=" << detectorSettings.confidence
                 << " imgsz=" << detectorSettings.imgsz
                 << " iou=" << detectorSettings.iou
                 << " device=" << detectorSettings.device
                 << " mode=" << detectorSettings.mode
                 << " classes=" << joinInts(detectorSettings.classes)
                 << " rows=" << detectorSettings.tiling.rows
                 << " cols=" << detectorSettings.tiling.cols
                 << " overlap=" << detectorSettings.tiling.overlap
                 << " merge_iou=" << detectorSettings.tiling.mergeIou;
    log(detectorInfo.str());
    log("Preview: enabled=" + std::string(config_.preview.enabled ? "true" : "false") +
        " every_n=" + std::to_string(config_.preview.everyN));

    ImageLoader loader(config_.imagesDir, config_.maxImages);
    const std::vector<ImageEntry> images = loader.list();
    log("Found images: " + std::to_string(images.size()));
    if (images.empty()) {
        log("No images found in: " + config_.imagesDir.string());
    }

    VehicleDetector detector(config_.detector);
    log("Model: " + detector.modelInfo());
    log("ONNX input size: " + std::to_string(detector.inputSize()));

    TrackTracker tracker;
    const TrackSettings& trackingSettings = tracker.settings();
    std::ostringstream trackingInfo;
    trackingInfo << "Tracking: min_iou=" << trackingSettings.minIoU
                 << " max_center_factor=" << trackingSettings.maxCenterDistanceFactor
                 << " max_size_ratio=" << trackingSettings.maxSizeRatio
                 << " max_missed_frames=" << trackingSettings.maxMissedFrames
                 << " max_time_gap_seconds=" << trackingSettings.maxTimeGapSeconds;
    log(trackingInfo.str());

    std::ofstream detectionsCsv(config_.outputDir / "detections.csv", std::ios::trunc);
    detectionsCsv << "timestamp,filename,class_id,class_name,confidence,x,y,width,height,bottom_x,bottom_y\n";

    std::ofstream occupancyCsv(config_.outputDir / "occupancy.csv", std::ios::trunc);
    occupancyCsv << "timestamp,filename,total,excluded,outside";
    const std::vector<std::string> zoneNames = parkingZoneNames(config_.zones);
    for (const auto& name : zoneNames) {
        occupancyCsv << "," << csvCell(name);
    }
    occupancyCsv << "\n";

    std::ofstream tracksCsv(config_.outputDir / "tracks.csv", std::ios::trunc);
    tracksCsv << "timestamp,filename,track_id,class_id,class_name,confidence,"
                 "x,y,width,height,bottom_x,bottom_y,parking_zone,match_type,first_seen,last_seen\n";

    OccupancyAnalyzer analyzer;
    std::size_t processed = 0;
    std::size_t skipped = 0;
    std::size_t trackedObservations = 0;
    std::size_t matchedObservations = 0;

    for (std::size_t index = 0; index < images.size(); ++index) {
        const ImageEntry& entry = images[index];
        cv::Mat image;
        try {
            if (!ImageLoader::load(entry.path, image)) {
                throw std::runtime_error("cv::imread returned an empty image");
            }
        } catch (const std::exception& error) {
            ++skipped;
            log("Skip damaged image " + entry.filename + ": " + error.what());
            continue;
        }

        const std::vector<Detection> detections = detector.detect(image);
        const FrameResult result = analyzer.analyze(entry.filename, entry.timestamp, detections,
                                                    config_.zones, image.size());

        for (const auto& detection : detections) {
            detectionsCsv << csvCell(entry.timestamp) << "," << csvCell(entry.filename) << ","
                          << detection.classId << "," << csvCell(className(detection.classId)) << ","
                          << std::fixed << std::setprecision(4) << detection.confidence << ","
                          << detection.box.x << "," << detection.box.y << ","
                          << detection.box.width << "," << detection.box.height << ","
                          << std::fixed << std::setprecision(2) << detection.bottomCenter.x << ","
                          << detection.bottomCenter.y << "\n";
        }

        occupancyCsv << csvCell(entry.timestamp) << "," << csvCell(entry.filename) << ","
                     << result.total << "," << result.excluded << "," << result.outside;
        for (const auto& name : zoneNames) {
            const auto found = result.parkingCounts.find(name);
            occupancyCsv << "," << (found == result.parkingCounts.end() ? 0 : found->second);
        }
        occupancyCsv << "\n";

        const TrackFrameResult tracking = tracker.update(entry.filename, entry.timestamp, detections, result);
        trackedObservations += tracking.records.size();
        matchedObservations += static_cast<std::size_t>(tracking.matched);
        for (const auto& record : tracking.records) {
            tracksCsv << csvCell(record.timestamp) << "," << csvCell(record.filename) << ","
                      << record.trackId << "," << record.detection.classId << ","
                      << csvCell(className(record.detection.classId)) << ","
                      << std::fixed << std::setprecision(4) << record.detection.confidence << ","
                      << record.detection.box.x << "," << record.detection.box.y << ","
                      << record.detection.box.width << "," << record.detection.box.height << ","
                      << std::fixed << std::setprecision(2) << record.detection.bottomCenter.x << ","
                      << record.detection.bottomCenter.y << "," << csvCell(record.zoneName) << ","
                      << (record.matched ? "matched" : "new") << ","
                      << csvCell(record.firstSeen) << "," << csvCell(record.lastSeen) << "\n";
        }

        if (config_.preview.enabled && index % static_cast<std::size_t>(config_.preview.everyN) == 0) {
            const cv::Mat preview = Visualizer::draw(image, detections, config_.zones, result);
            const std::filesystem::path output =
                previewDir / (runId + "_" + entry.path.stem().string() + "_preview.jpg");
            if (cv::imwrite(output.string(), preview, {cv::IMWRITE_JPEG_QUALITY, 90})) {
                log("Preview: " + output.string());
            } else {
                log("Preview failed: " + output.string());
            }
        }

        ++processed;
        log("[" + std::to_string(index + 1) + "/" + std::to_string(images.size()) + "] " + entry.filename +
            " parking=" + std::to_string(result.total) +
            " excluded=" + std::to_string(result.excluded) +
            " outside=" + std::to_string(result.outside) +
            " tracks_new=" + std::to_string(tracking.created) +
            " tracks_matched=" + std::to_string(tracking.matched));
    }

    std::ostringstream summary;
    summary << "{\n";
    summary << "  \"model\": {\n";
    summary << "    \"info\": " << jsonString(detector.modelInfo()) << ",\n";
    summary << "    \"configured_imgsz\": " << config_.detector.imgsz << ",\n";
    summary << "    \"effective_imgsz\": " << detector.inputSize() << ",\n";
    summary << "    \"confidence\": " << config_.detector.confidence << ",\n";
    summary << "    \"iou\": " << config_.detector.iou << ",\n";
    summary << "    \"device\": " << jsonString(config_.detector.device) << ",\n";
    summary << "    \"classes\": [";
    for (std::size_t i = 0; i < config_.detector.classes.size(); ++i) {
        if (i > 0) {
            summary << ", ";
        }
        summary << config_.detector.classes[i];
    }
    summary << "]\n";
    summary << "  },\n";
    summary << "  \"mode\": " << jsonString(config_.detector.mode) << ",\n";
    summary << "  \"tiling\": {\n";
    summary << "    \"enabled\": " << (config_.detector.mode == "tiling" ? "true" : "false") << ",\n";
    summary << "    \"rows\": " << config_.detector.tiling.rows << ",\n";
    summary << "    \"cols\": " << config_.detector.tiling.cols << ",\n";
    summary << "    \"overlap\": " << config_.detector.tiling.overlap << ",\n";
    summary << "    \"merge_iou\": " << config_.detector.tiling.mergeIou << "\n";
    summary << "  },\n";
    summary << "  \"processing\": {\n";
    summary << "    \"images_found\": " << images.size() << ",\n";
    summary << "    \"processed\": " << processed << ",\n";
    summary << "    \"skipped\": " << skipped << "\n";
    summary << "  },\n";
    summary << "  \"tracking\": {\n";
    summary << "    \"tracks_created\": " << tracker.tracksCreated() << ",\n";
    summary << "    \"active_tracks\": " << tracker.activeTrackCount() << ",\n";
    summary << "    \"observations\": " << trackedObservations << ",\n";
    summary << "    \"matched_observations\": " << matchedObservations << ",\n";
    summary << "    \"min_iou\": " << trackingSettings.minIoU << ",\n";
    summary << "    \"max_center_distance_factor\": " << trackingSettings.maxCenterDistanceFactor << ",\n";
    summary << "    \"max_size_ratio\": " << trackingSettings.maxSizeRatio << ",\n";
    summary << "    \"max_missed_frames\": " << trackingSettings.maxMissedFrames << ",\n";
    summary << "    \"max_time_gap_seconds\": " << trackingSettings.maxTimeGapSeconds << "\n";
    summary << "  },\n";
    summary << "  \"zones\": [\n";
    for (std::size_t i = 0; i < config_.zones.size(); ++i) {
        const auto& zone = config_.zones[i];
        summary << "    {\"name\": " << jsonString(zone.name)
                << ", \"type\": " << jsonString(ZoneManager::typeToString(zone.type))
                << ", \"enabled\": " << (zone.enabled ? "true" : "false")
                << ", \"points\": " << zone.points.size() << "}";
        if (i + 1 < config_.zones.size()) {
            summary << ",";
        }
        summary << "\n";
    }
    summary << "  ]\n";
    summary << "}\n";

    std::ofstream summaryFile(config_.outputDir / "summary.json", std::ios::trunc);
    summaryFile << summary.str();

    log("Finished. processed=" + std::to_string(processed) + " skipped=" + std::to_string(skipped));
    return 0;
}

}
