#ifndef PARKING_TRACK_TRACKER_HPP
#define PARKING_TRACK_TRACKER_HPP

#include "parking/OccupancyAnalyzer.hpp"
#include "parking/VehicleDetector.hpp"

#include <cstddef>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

namespace parking {

struct TrackSettings {
    double minIoU = 0.40;
    double maxCenterDistanceFactor = 0.50;
    double maxSizeRatio = 2.0;
    int maxMissedFrames = 2;
    std::time_t maxTimeGapSeconds = 300;
};

struct TrackObservation {
    std::string timestamp;
    std::string filename;
    Detection detection;
    std::string zoneName;
};

struct TrackRecord {
    int trackId = 0;
    std::string timestamp;
    std::string filename;
    Detection detection;
    std::string zoneName;
    bool matched = false;
    std::string firstSeen;
    std::string lastSeen;
    std::size_t observationCount = 0;
};

struct TrackFrameResult {
    std::vector<TrackRecord> records;
    int matched = 0;
    int created = 0;
    int active = 0;
};

class TrackTracker {
public:
    explicit TrackTracker(TrackSettings settings = {});
    ~TrackTracker();

    TrackFrameResult update(const std::string& filename,
                            const std::string& timestamp,
                            const std::vector<Detection>& detections,
                            const FrameResult& frame);

    const TrackSettings& settings() const;
    int tracksCreated() const;
    std::size_t activeTrackCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}

#endif
