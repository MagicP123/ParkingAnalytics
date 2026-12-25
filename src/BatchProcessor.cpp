#include "parking/Batch.hpp"

#include "parking/ImageLoader.hpp"
#include "parking/OccupancyAnalyzer.hpp"
#include "parking/Sha256.hpp"
#include "parking/TimeUtils.hpp"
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
#include <unordered_set>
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
                    escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                            << static_cast<int>(c);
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

bool writeJpeg(const std::filesystem::path& path, const cv::Mat& image, int quality) {
    std::vector<uchar> buffer;
    try {
        if (!cv::imencode(".jpg", image, buffer, {cv::IMWRITE_JPEG_QUALITY, quality})) {
            return false;
        }
    } catch (const cv::Exception&) {
        return false;
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output.write(reinterpret_cast<const char*>(buffer.data()),
                 static_cast<std::streamsize>(buffer.size()));
    return static_cast<bool>(output);
}

}  // namespace

std::string BatchProcessor::makeRunId() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t raw = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &raw);
#else
    localtime_r(&raw, &local);
#endif
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::ostringstream out;
    out << std::put_time(&local, "%Y%m%d_%H%M%S") << "_" << std::setw(3) << std::setfill('0')
        << milliseconds;
    return out.str();
}

BatchResult BatchProcessor::run(AppConfig config, const BatchOptions& options) {
    BatchResult result;
    const auto started = std::chrono::steady_clock::now();
    result.runId = options.runId.empty() ? makeRunId() : options.runId;
    if (!options.imagesDir.empty()) {
        config.imagesDir = options.imagesDir;
    }
    if (!options.outputDir.empty()) {
        config.outputDir = options.outputDir;
    }
    result.outputDir = config.outputDir;
    result.markedOutputDir =
        options.markedOutputDir.empty() ? config.outputDir : options.markedOutputDir;
    result.logPath = config.outputDir / "processing.log";

    auto elapsedSeconds = [&]() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    };

    try {
        std::filesystem::create_directories(config.outputDir);
        if (options.previewEnabled) {
            std::filesystem::create_directories(result.markedOutputDir);
        }

        std::ofstream logFile(result.logPath, std::ios::trunc);
        auto log = [&](const std::string& message) {
            if (options.log) {
                try {
                    options.log(message);
                } catch (...) {
                }
            }
            if (logFile) {
                logFile << message << std::endl;
            }
        };
        auto notify = [&](const BatchProgress& progress) {
            if (options.progress) {
                try {
                    options.progress(progress);
                } catch (...) {
                }
            }
        };

        log("Run: " + result.runId);
        log("Config: " + std::filesystem::absolute(config.configPath).lexically_normal().u8string());
        log("Images: " + config.imagesDir.u8string());
        log("Output: " + config.outputDir.u8string());
        log("Marked output: " + result.markedOutputDir.u8string());
        log("Zones: " + std::to_string(config.zones.size()));
        for (const auto& zone : config.zones) {
            log("  zone name=" + zone.name + " type=" + ZoneManager::typeToString(zone.type) +
                " enabled=" + (zone.enabled ? "true" : "false") +
                " points=" + std::to_string(zone.points.size()));
        }

        const DetectorSettings& detectorSettings = config.detector;
        const std::string processingMode =
            detectorSettings.mode.empty() ? std::string("whole") : detectorSettings.mode;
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
        log("Model file: " + detectorSettings.modelPath.u8string());

        const bool previewEnabled = options.previewEnabled;
        const int previewEveryN = std::max(1, options.previewEveryN);
        log("Marked images: enabled=" + std::string(previewEnabled ? "true" : "false") +
            " every_n=" + std::to_string(previewEveryN));
        if (options.forceReprocess) {
            log("Reprocessing: forced; history skip is disabled");
        } else if (!options.processedHashes.empty()) {
            log("History: " + std::to_string(options.processedHashes.size()) +
                " processed image hashes for this detector version; matches will be skipped");
        }

        ImageLoader loader(config.imagesDir, config.maxImages);
        std::vector<ImageEntry> images = loader.list();
        if (options.captureFrom > 0 || options.captureTo > 0 ||
            options.requireFilenameCaptureTime) {
            images.erase(std::remove_if(images.begin(), images.end(), [&](const ImageEntry& entry) {
                if (options.requireFilenameCaptureTime && !entry.captureTimeFromFilename) {
                    return true;
                }
                if (options.captureFrom > 0 && entry.captureTime < options.captureFrom) {
                    return true;
                }
                return options.captureTo > 0 && entry.captureTime >= options.captureTo;
            }), images.end());
        }
        result.imagesFound = static_cast<int>(images.size());
        log("Found images: " + std::to_string(images.size()));
        if (images.empty()) {
            log("No images found in: " + config.imagesDir.u8string());
        }

        VehicleDetector detector(config.detector);
        result.modelInfo = detector.modelInfo();
        result.inputSize = detector.inputSize();
        log("Model: " + result.modelInfo);
        log("ONNX input size: " + std::to_string(result.inputSize));

        TrackTracker tracker;
        const TrackSettings& trackingSettings = tracker.settings();
        std::ostringstream trackingInfo;
        trackingInfo << "Tracking: min_iou=" << trackingSettings.minIoU
                     << " max_center_factor=" << trackingSettings.maxCenterDistanceFactor
                     << " max_size_ratio=" << trackingSettings.maxSizeRatio
                     << " max_missed_frames=" << trackingSettings.maxMissedFrames
                     << " max_time_gap_seconds=" << trackingSettings.maxTimeGapSeconds;
        log(trackingInfo.str());

        std::ofstream detectionsCsv(config.outputDir / "detections.csv", std::ios::trunc);
        detectionsCsv << "timestamp,filename,class_id,class_name,confidence,x,y,width,height,"
                         "bottom_x,bottom_y\n";

        std::ofstream occupancyCsv(config.outputDir / "occupancy.csv", std::ios::trunc);
        occupancyCsv << "timestamp,filename,total,excluded,outside";
        const std::vector<std::string> zoneNames = parkingZoneNames(config.zones);
        for (const auto& name : zoneNames) {
            occupancyCsv << "," << csvCell(name);
        }
        occupancyCsv << "\n";

        std::ofstream tracksCsv(config.outputDir / "tracks.csv", std::ios::trunc);
        tracksCsv << "timestamp,filename,track_id,class_id,class_name,confidence,"
                     "x,y,width,height,bottom_x,bottom_y,parking_zone,match_type,first_seen,last_seen\n";

        OccupancyAnalyzer analyzer;
        std::unordered_set<std::string> processedHashes;
        if (!options.forceReprocess) {
            processedHashes.reserve(options.processedHashes.size());
            processedHashes.insert(options.processedHashes.begin(), options.processedHashes.end());
        }
        int skipped = 0;
        int processed = 0;
        int alreadyProcessed = 0;
        int trackedObservations = 0;
        int matchedObservations = 0;

        BatchProgress progressBase;
        progressBase.total = static_cast<int>(images.size());
        notify(progressBase);

        for (std::size_t index = 0; index < images.size(); ++index) {
            if (options.cancel != nullptr && options.cancel->load()) {
                result.cancelled = true;
                log("Cancelled by user");
                break;
            }

            const ImageEntry& entry = images[index];
            const int position = static_cast<int>(index + 1);
            auto publishProgress = [&](const std::string& filename, int cars, int created,
                                       int matched) {
                BatchProgress progress;
                progress.current = position;
                progress.total = static_cast<int>(images.size());
                progress.processed = processed;
                progress.alreadyProcessed = alreadyProcessed;
                progress.skipped = skipped;
                progress.filename = filename;
                progress.cars = cars;
                progress.tracksCreated = created;
                progress.tracksMatched = matched;
                notify(progress);
            };

            // Content hash, not the file name, is the identity of a photo.
            // Hash failures are non-fatal: the image is still processed, but
            // cannot be skipped on the next run.
            std::string imageHash;
            bool hashKnown = false;
            try {
                imageHash = sha256File(entry.path);
                hashKnown = true;
            } catch (const std::exception& error) {
                log("SHA-256 failed for " + entry.filename + ": " + error.what());
            }

            if (!options.forceReprocess && hashKnown &&
                processedHashes.find(imageHash) != processedHashes.end()) {
                ++alreadyProcessed;
                log("[" + std::to_string(position) + "/" + std::to_string(images.size()) + "] " +
                    entry.filename + " already processed (sha256=" + imageHash.substr(0, 16) +
                    "...)");
                publishProgress(entry.filename, 0, 0, 0);
                continue;
            }

            cv::Mat image;
            try {
                if (!ImageLoader::load(entry.path, image)) {
                    throw std::runtime_error("cv::imdecode returned an empty image");
                }
            } catch (const std::exception& error) {
                ++skipped;
                const std::string message = "Skip damaged image " + entry.filename + ": " + error.what();
                result.errors.push_back(message);
                log(message);
                publishProgress(entry.filename, 0, 0, 0);
                continue;
            }

            std::vector<Detection> detections;
            try {
                detections = detector.detect(image);
            } catch (const std::exception& error) {
                ++skipped;
                const std::string message =
                    "Detector error on " + entry.filename + ": " + error.what();
                result.errors.push_back(message);
                log(message);
                publishProgress(entry.filename, 0, 0, 0);
                continue;
            }

            const FrameResult frame =
                analyzer.analyze(entry.filename, entry.timestamp, detections, config.zones, image.size());

            double confidenceSum = 0.0;
            int lowConfidence = 0;
            for (const auto& detection : detections) {
                confidenceSum += detection.confidence;
                if (detection.confidence < static_cast<float>(options.lowConfidenceThreshold)) {
                    ++lowConfidence;
                }
            }

            FrameRecord record;
            record.imageName = entry.filename;
            record.imagePath = entry.path.u8string();
            record.imageSha256 = imageHash;
            record.processingMode = processingMode;
            record.captureTimeFromFilename = entry.captureTimeFromFilename;
            record.capturedEpoch = entry.captureTime;
            if (record.capturedEpoch <= 0) {
                if (const auto parsed = parseTimestampText(entry.timestamp)) {
                    record.capturedEpoch = *parsed;
                }
            }
            record.capturedAt =
                record.capturedEpoch > 0 ? formatIso(record.capturedEpoch) : entry.timestamp;
            record.total = frame.total;
            record.excluded = frame.excluded;
            record.outside = frame.outside;
            for (const auto& name : zoneNames) {
                const auto found = frame.parkingCounts.find(name);
                record.zoneCounts[name] = found == frame.parkingCounts.end() ? 0 : found->second;
            }
            if (!detections.empty()) {
                record.meanConfidence =
                    confidenceSum / static_cast<double>(detections.size());
                record.lowConfidenceRatio =
                    static_cast<double>(lowConfidence) / static_cast<double>(detections.size());
            }
            std::vector<std::string> flags;
            if (!detections.empty() &&
                record.meanConfidence < options.lowConfidenceThreshold) {
                flags.push_back("low_confidence");
            }
            if (!detections.empty() &&
                record.lowConfidenceRatio > options.lowConfidenceRatio) {
                flags.push_back("many_low_confidence");
            }
            if (!entry.captureTimeFromFilename) {
                flags.push_back("capture_time_from_file_mtime");
            }
            const int captureHour = record.capturedEpoch > 0 ? hourOfDay(record.capturedEpoch) : 12;
            if (record.total == 0 && captureHour >= 7 && captureHour <= 19) {
                flags.push_back("zero_daytime");
            }
            for (std::size_t i = 0; i < flags.size(); ++i) {
                if (i > 0) {
                    record.qualityFlags += ';';
                }
                record.qualityFlags += flags[i];
            }

            for (const auto& detection : detections) {
                detectionsCsv << csvCell(entry.timestamp) << "," << csvCell(entry.filename) << ","
                              << detection.classId << "," << csvCell(className(detection.classId))
                              << "," << std::fixed << std::setprecision(4) << detection.confidence
                              << "," << detection.box.x << "," << detection.box.y << ","
                              << detection.box.width << "," << detection.box.height << ","
                              << std::fixed << std::setprecision(2) << detection.bottomCenter.x
                              << "," << detection.bottomCenter.y << "\n";
            }

            occupancyCsv << csvCell(entry.timestamp) << "," << csvCell(entry.filename) << ","
                         << frame.total << "," << frame.excluded << "," << frame.outside;
            for (const auto& name : zoneNames) {
                occupancyCsv << "," << record.zoneCounts[name];
            }
            occupancyCsv << "\n";

            const TrackFrameResult tracking =
                tracker.update(entry.filename, entry.timestamp, detections, frame);
            trackedObservations += static_cast<int>(tracking.records.size());
            matchedObservations += tracking.matched;
            for (const auto& track : tracking.records) {
                tracksCsv << csvCell(track.timestamp) << "," << csvCell(track.filename) << ","
                          << track.trackId << "," << track.detection.classId << ","
                          << csvCell(className(track.detection.classId)) << "," << std::fixed
                          << std::setprecision(4) << track.detection.confidence << ","
                          << track.detection.box.x << "," << track.detection.box.y << ","
                          << track.detection.box.width << "," << track.detection.box.height << ","
                          << std::fixed << std::setprecision(2) << track.detection.bottomCenter.x
                          << "," << track.detection.bottomCenter.y << ","
                          << csvCell(track.zoneName) << ","
                          << (track.matched ? "matched" : "new") << ","
                          << csvCell(track.firstSeen) << "," << csvCell(track.lastSeen) << "\n";
            }

            if (previewEnabled && index % static_cast<std::size_t>(previewEveryN) == 0) {
                const cv::Mat marked = Visualizer::draw(image, detections, config.zones, frame);
                const std::filesystem::path relativeOutput =
                    markedOutputRelativePath(entry.relativePath.empty()
                                                 ? std::filesystem::path(entry.filename)
                                                 : entry.relativePath,
                                             processingMode);
                const std::filesystem::path markedPath =
                    (result.markedOutputDir / relativeOutput).lexically_normal();
                std::error_code directoryError;
                std::filesystem::create_directories(markedPath.parent_path(), directoryError);
                if (!directoryError && writeJpeg(markedPath, marked, 90)) {
                    result.previewFiles.push_back(markedPath.u8string());
                    log("Marked: " + markedPath.u8string());
                } else {
                    const std::string message =
                        "Marked image failed: " + markedPath.u8string() +
                        (directoryError ? " (" + directoryError.message() + ")" : "");
                    result.errors.push_back(message);
                    log(message);
                }
            }

            result.frames.push_back(std::move(record));
            if (hashKnown && !options.forceReprocess) {
                processedHashes.insert(imageHash);
            }
            ++processed;
            log("[" + std::to_string(position) + "/" + std::to_string(images.size()) + "] " +
                entry.filename + " parking=" + std::to_string(frame.total) +
                " excluded=" + std::to_string(frame.excluded) +
                " outside=" + std::to_string(frame.outside) +
                " tracks_new=" + std::to_string(tracking.created) +
                " tracks_matched=" + std::to_string(tracking.matched));

            publishProgress(entry.filename, frame.total, tracking.created, tracking.matched);
        }

        result.imagesFound = static_cast<int>(images.size());
        result.processed = processed;
        result.alreadyProcessed = alreadyProcessed;
        result.skipped = skipped;
        result.tracksCreated = tracker.tracksCreated();
        result.activeTracks = static_cast<int>(tracker.activeTrackCount());
        result.trackedObservations = trackedObservations;
        result.matchedObservations = matchedObservations;
        result.elapsedSeconds = elapsedSeconds();
        result.success = !result.cancelled;

        std::ostringstream summary;
        summary << "{\n";
        summary << "  \"run_id\": " << jsonString(result.runId) << ",\n";
        summary << "  \"status\": " << jsonString(result.cancelled ? "cancelled" : "completed") << ",\n";
        summary << "  \"output_dir\": " << jsonString(config.outputDir.u8string()) << ",\n";
        summary << "  \"marked_output_dir\": " << jsonString(result.markedOutputDir.u8string()) << ",\n";
        summary << "  \"model\": {\n";
        summary << "    \"info\": " << jsonString(result.modelInfo) << ",\n";
        summary << "    \"path\": " << jsonString(detectorSettings.modelPath.u8string()) << ",\n";
        summary << "    \"configured_imgsz\": " << detectorSettings.imgsz << ",\n";
        summary << "    \"effective_imgsz\": " << detector.inputSize() << ",\n";
        summary << "    \"confidence\": " << detectorSettings.confidence << ",\n";
        summary << "    \"iou\": " << detectorSettings.iou << ",\n";
        summary << "    \"device\": " << jsonString(detectorSettings.device) << ",\n";
        summary << "    \"classes\": [";
        for (std::size_t i = 0; i < detectorSettings.classes.size(); ++i) {
            if (i > 0) {
                summary << ", ";
            }
            summary << detectorSettings.classes[i];
        }
        summary << "]\n";
        summary << "  },\n";
        summary << "  \"mode\": " << jsonString(detectorSettings.mode) << ",\n";
        summary << "  \"tiling\": {\n";
        summary << "    \"enabled\": " << (detectorSettings.mode == "tiling" ? "true" : "false") << ",\n";
        summary << "    \"rows\": " << detectorSettings.tiling.rows << ",\n";
        summary << "    \"cols\": " << detectorSettings.tiling.cols << ",\n";
        summary << "    \"overlap\": " << detectorSettings.tiling.overlap << ",\n";
        summary << "    \"merge_iou\": " << detectorSettings.tiling.mergeIou << "\n";
        summary << "  },\n";
        summary << "  \"processing\": {\n";
        summary << "    \"images_found\": " << images.size() << ",\n";
        summary << "    \"processed\": " << processed << ",\n";
        summary << "    \"new_images\": " << processed << ",\n";
        summary << "    \"already_processed\": " << alreadyProcessed << ",\n";
        summary << "    \"skipped\": " << skipped << ",\n";
        summary << "    \"force_reprocess\": " << (options.forceReprocess ? "true" : "false") << ",\n";
        summary << "    \"marked_images\": " << result.previewFiles.size() << ",\n";
        summary << "    \"elapsed_seconds\": " << result.elapsedSeconds << "\n";
        summary << "  },\n";
        summary << "  \"tracking\": {\n";
        summary << "    \"tracks_created\": " << result.tracksCreated << ",\n";
        summary << "    \"active_tracks\": " << result.activeTracks << ",\n";
        summary << "    \"observations\": " << trackedObservations << ",\n";
        summary << "    \"matched_observations\": " << matchedObservations << ",\n";
        summary << "    \"min_iou\": " << trackingSettings.minIoU << ",\n";
        summary << "    \"max_center_distance_factor\": " << trackingSettings.maxCenterDistanceFactor << ",\n";
        summary << "    \"max_size_ratio\": " << trackingSettings.maxSizeRatio << ",\n";
        summary << "    \"max_missed_frames\": " << trackingSettings.maxMissedFrames << ",\n";
        summary << "    \"max_time_gap_seconds\": " << trackingSettings.maxTimeGapSeconds << "\n";
        summary << "  },\n";
        summary << "  \"zones\": [\n";
        for (std::size_t i = 0; i < config.zones.size(); ++i) {
            const auto& zone = config.zones[i];
            summary << "    {\"name\": " << jsonString(zone.name)
                    << ", \"type\": " << jsonString(ZoneManager::typeToString(zone.type))
                    << ", \"enabled\": " << (zone.enabled ? "true" : "false")
                    << ", \"points\": " << zone.points.size() << "}";
            if (i + 1 < config.zones.size()) {
                summary << ",";
            }
            summary << "\n";
        }
        summary << "  ]\n";
        summary << "}\n";

        std::ofstream summaryFile(config.outputDir / "summary.json", std::ios::trunc);
        summaryFile << summary.str();
        log("Finished. new=" + std::to_string(processed) +
            " already_processed=" + std::to_string(alreadyProcessed) +
            " skipped=" + std::to_string(skipped) +
            " elapsed_seconds=" + std::to_string(result.elapsedSeconds));
    } catch (const std::exception& error) {
        result.success = false;
        result.error = error.what();
        result.elapsedSeconds = elapsedSeconds();
    }
    return result;
}

}  // namespace parking
