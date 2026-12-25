#ifndef PARKING_DATABASE_HPP
#define PARKING_DATABASE_HPP

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;

namespace parking {

struct DetectorVersion {
    int id = 0;
    std::string name;
    std::string path;
    std::string sha256;
    std::string paramsJson;
    std::string qualityNote;
    std::string createdAt;
};

struct BatchRecord {
    int id = 0;
    std::string startedAt;
    std::string finishedAt;
    std::string sourceDir;
    std::string outputDir;
    int detectorVersionId = 0;
    std::string status = "running";
    int imagesTotal = 0;
    int imagesProcessed = 0;
    int imagesSkipped = 0;
    std::string modelInfo;
    std::string note;
};

struct FrameObservation {
    int64_t id = 0;
    int batchId = 0;
    int detectorVersionId = 0;
    std::string imageName;
    std::string imagePath;
    std::string capturedAt;
    std::time_t capturedEpoch = 0;
    int total = 0;
    int excluded = 0;
    int outside = 0;
    double meanConfidence = 0.0;
    double lowConfidenceRatio = 0.0;
    std::string qualityFlags;
    // SHA-256 of the source image bytes and the processing mode. Used to skip
    // already processed photos regardless of their file names.
    std::string imageSha256;
    std::string processingMode;
    std::map<std::string, int> zoneCounts;
};

struct DatabaseStats {
    int64_t observations = 0;
    int64_t zones = 0;
    int detectorVersions = 0;
    int batches = 0;
    std::time_t firstEpoch = 0;
    std::time_t lastEpoch = 0;
    std::uintmax_t fileBytes = 0;
    int activeVersionId = 0;
    bool integrityOk = false;
    std::string integrityReport;
};

struct CoverageDay {
    std::time_t dayStart = 0;
    int observations = 0;
    int observedBins = 0;
    int zeroVehicleObservations = 0;
    int untrustedTimestampObservations = 0;
    int firstMinute = -1;
    int lastMinute = -1;
    std::vector<int> observationsPerBin;
    std::vector<int> vehiclesPerBin;
    std::vector<std::string> missingRanges;
};

struct ModelComparison {
    int versionA = 0;
    int versionB = 0;
    int framesA = 0;
    int framesB = 0;
    int commonFrames = 0;
    double meanTotalA = 0.0;
    double meanTotalB = 0.0;
    double meanAbsDiff = 0.0;
    double meanSignedDiff = 0.0;
    std::map<std::string, double> zoneMeanAbsDiff;
};

struct StoredForecast {
    int id = 0;
    std::string createdAt;
    std::string mode;          // "point" or "daily"
    std::string targetZone;    // empty = all parking
    std::string originAt;
    std::string targetAt;
    double horizonHours = 0.0;
    std::string method;
    double value = 0.0;
    double lowerBound = 0.0;
    double upperBound = 0.0;
    double occupancyPercent = 0.0;
    std::string reliability;
    std::string status;
    std::string detailsJson;
};

class Database {
public:
    explicit Database(const std::filesystem::path& path);
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    const std::filesystem::path& path() const;
    bool isOpen() const;
    void exec(const std::string& sql);

    int upsertDetectorVersion(const DetectorVersion& version);
    std::vector<DetectorVersion> detectorVersions() const;
    std::optional<DetectorVersion> detectorVersion(int id) const;
    std::optional<DetectorVersion> detectorVersionBySha(const std::string& sha256) const;

    int beginBatch(const BatchRecord& batch);
    void finishBatch(int batchId, const std::string& status, int processed, int skipped,
                     const std::string& note = {});
    std::vector<BatchRecord> batches(int limit = 30) const;

    int64_t upsertObservation(const FrameObservation& observation, int batchId, int detectorVersionId);
    bool observationExists(const std::string& imageName, std::time_t capturedEpoch, int versionId) const;
    // Distinct non-empty SHA-256 hashes. versionId == 0 means all detector versions.
    std::vector<std::string> processedImageHashes(int versionId) const;
    std::vector<FrameObservation> observations(std::time_t fromEpoch, std::time_t toEpoch,
                                               int versionId, int limit = 0,
                                               bool ascending = true) const;
    std::vector<FrameObservation> observationsForVersion(int versionId) const;
    CoverageDay coverageDay(std::time_t dayStart, int versionId, int binMinutes = 10) const;
    std::vector<std::time_t> observationDays(int versionId, std::time_t fromEpoch,
                                             std::time_t toEpoch) const;
    std::vector<int> detectorVersionsForDay(std::time_t day) const;
    void replaceObservationRange(std::time_t fromEpoch, std::time_t toEpoch, int versionId,
                                 int batchId, const std::vector<FrameObservation>& observations);
    std::optional<FrameObservation> latestObservation(int versionId) const;

    int activeDetectorVersion();
    void setActiveDetectorVersion(int versionId);

    std::string setting(const std::string& key, const std::string& fallback = {}) const;
    void setSetting(const std::string& key, const std::string& value);

    DatabaseStats stats();
    ModelComparison compareDetectorVersions(int versionA, int versionB) const;
    bool checkIntegrity(std::string& report);

    int saveForecast(const StoredForecast& forecast);
    std::vector<StoredForecast> recentForecasts(int limit = 20) const;

private:
    void createSchema();
    sqlite3* handleOrThrow() const;

    sqlite3* db_ = nullptr;
    std::filesystem::path path_;
};

}  // namespace parking

#endif
