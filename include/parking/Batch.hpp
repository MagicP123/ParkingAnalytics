#ifndef PARKING_BATCH_HPP
#define PARKING_BATCH_HPP

#include "parking/Config.hpp"

#include <atomic>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace parking {

struct FrameRecord {
    std::string imageName;
    std::string imagePath;
    std::string imageSha256;
    std::string processingMode;
    std::string capturedAt;
    std::time_t capturedEpoch = 0;
    int total = 0;
    int excluded = 0;
    int outside = 0;
    std::map<std::string, int> zoneCounts;
    double meanConfidence = 0.0;
    double lowConfidenceRatio = 0.0;
    std::string qualityFlags;
    bool captureTimeFromFilename = false;
};

struct BatchProgress {
    // Number of input images examined so far (new, already processed or failed).
    int current = 0;
    int total = 0;
    int processed = 0;         // newly processed images
    int alreadyProcessed = 0;  // skipped because their SHA-256 is already in history
    int skipped = 0;           // damaged images or detector errors
    std::string filename;
    int cars = 0;
    int tracksCreated = 0;
    int tracksMatched = 0;
};

struct BatchOptions {
    std::filesystem::path imagesDir;
    std::filesystem::path outputDir;
    // Root directory for marked JPEGs. Empty means "use outputDir".
    std::filesystem::path markedOutputDir;
    std::string runId;
    bool previewEnabled = true;
    int previewEveryN = 1;
    int lowConfidenceThreshold = 0.5;
    double lowConfidenceRatio = 0.3;
    // SHA-256 hashes already stored for the current detector version. Matching
    // images are skipped unless forceReprocess is set. BatchProcessor also
    // adds hashes processed during the current run to avoid duplicates.
    std::vector<std::string> processedHashes;
    bool forceReprocess = false;
    // Optional half-open capture-time range [from, to). Images whose time
    // cannot be parsed from their filename are excluded from scoped runs.
    std::time_t captureFrom = 0;
    std::time_t captureTo = 0;
    bool requireFilenameCaptureTime = false;
    std::function<void(const BatchProgress&)> progress;
    std::function<void(const std::string&)> log;
    std::atomic<bool>* cancel = nullptr;
};

struct BatchResult {
    bool success = false;
    bool cancelled = false;
    std::string error;
    std::string runId;
    std::filesystem::path outputDir;
    std::filesystem::path markedOutputDir;
    std::filesystem::path logPath;
    std::string modelInfo;
    int inputSize = 0;
    int imagesFound = 0;
    int processed = 0;         // newly processed images
    int alreadyProcessed = 0;  // skipped because SHA-256 is already in history
    int skipped = 0;           // damaged images or detector errors
    int tracksCreated = 0;
    int activeTracks = 0;
    int trackedObservations = 0;
    int matchedObservations = 0;
    double elapsedSeconds = 0.0;
    std::vector<FrameRecord> frames;
    std::vector<std::string> errors;
    std::vector<std::string> previewFiles;
};

class BatchProcessor {
public:
    static BatchResult run(AppConfig config, const BatchOptions& options);
    static std::string makeRunId();
};

}  // namespace parking

#endif
