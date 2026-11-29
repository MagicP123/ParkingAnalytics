#include "parking/TrackTracker.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace parking {
namespace {

double intersectionOverUnion(const cv::Rect& a, const cv::Rect& b) {
    const cv::Rect intersection = a & b;
    if (intersection.empty()) {
        return 0.0;
    }
    const double areaA = static_cast<double>(a.width) * a.height;
    const double areaB = static_cast<double>(b.width) * b.height;
    const double common = static_cast<double>(intersection.width) * intersection.height;
    const double total = areaA + areaB - common;
    return total > 0.0 ? common / total : 0.0;
}

double centerDistance(const cv::Rect& a, const cv::Rect& b) {
    const cv::Point2f centerA(static_cast<float>(a.x) + a.width / 2.0f,
                              static_cast<float>(a.y) + a.height / 2.0f);
    const cv::Point2f centerB(static_cast<float>(b.x) + b.width / 2.0f,
                              static_cast<float>(b.y) + b.height / 2.0f);
    return std::hypot(centerA.x - centerB.x, centerA.y - centerB.y);
}

double sizeRatio(const cv::Rect& a, const cv::Rect& b) {
    const double widthRatio = std::max(a.width, b.width) / static_cast<double>(std::max(1, std::min(a.width, b.width)));
    const double heightRatio = std::max(a.height, b.height) / static_cast<double>(std::max(1, std::min(a.height, b.height)));
    return std::max(widthRatio, heightRatio);
}

bool parseTimestamp(const std::string& text, std::time_t& result) {
    std::tm parsed{};
    std::istringstream input(text);
    input >> std::get_time(&parsed, "%Y%m%d_%H%M%S");
    if (input.fail()) {
        return false;
    }
    parsed.tm_isdst = -1;
    const std::time_t value = std::mktime(&parsed);
    if (value == static_cast<std::time_t>(-1)) {
        return false;
    }
    result = value;
    return true;
}

bool isParkingDetection(const FrameResult& frame, std::size_t index) {
    return index < frame.assignments.size() && frame.assignments[index].hit == ZoneHit::Parking;
}

}

struct TrackTracker::Impl {
    struct TrackState {
        int id = 0;
        int classId = -1;
        std::vector<TrackObservation> observations;
        int missed = 0;
        int lastFrameIndex = 0;
    };

    struct MatchCandidate {
        std::size_t detectionIndex = 0;
        std::size_t trackIndex = 0;
        double cost = 0.0;
    };

    explicit Impl(TrackSettings value) : settings(value) {
    }

    bool canMatch(const Detection& detection,
                  const TrackState& track,
                  std::time_t currentTime,
                  bool hasCurrentTime) const {
        if (detection.classId != track.classId || track.observations.empty()) {
            return false;
        }
        if (hasCurrentTime) {
            std::time_t lastTime = 0;
            if (parseTimestamp(track.observations.back().timestamp, lastTime)) {
                const double gap = std::difftime(currentTime, lastTime);
                if (gap < 0.0 || gap > static_cast<double>(settings.maxTimeGapSeconds)) {
                    return false;
                }
            }
        }

        const Detection& last = track.observations.back().detection;
        const double overlap = intersectionOverUnion(detection.box, last.box);
        if (overlap < settings.minIoU) {
            return false;
        }
        const double distance = centerDistance(detection.box, last.box);
        const double referenceSize = std::max({detection.box.width, detection.box.height,
                                               last.box.width, last.box.height});
        if (distance > settings.maxCenterDistanceFactor * referenceSize) {
            return false;
        }
        return sizeRatio(detection.box, last.box) <= settings.maxSizeRatio;
    }

    double matchCost(const Detection& detection, const TrackState& track) const {
        const Detection& last = track.observations.back().detection;
        const double overlap = intersectionOverUnion(detection.box, last.box);
        const double distance = centerDistance(detection.box, last.box);
        const double referenceSize = std::max({detection.box.width, detection.box.height,
                                               last.box.width, last.box.height});
        return (1.0 - overlap) + 0.5 * distance / std::max(1.0, referenceSize) +
               0.1 * std::log(sizeRatio(detection.box, last.box));
    }

    TrackSettings settings;
    int nextId = 1;
    int frameIndex = 0;
    std::vector<TrackState> tracks;
};

TrackTracker::TrackTracker(TrackSettings settings) : impl_(std::make_unique<Impl>(settings)) {
}

TrackTracker::~TrackTracker() = default;

TrackFrameResult TrackTracker::update(const std::string& filename,
                                      const std::string& timestamp,
                                      const std::vector<Detection>& detections,
                                      const FrameResult& frame) {
    Impl& state = *impl_;
    ++state.frameIndex;

    const int allowedFrameGap = state.settings.maxMissedFrames + 1;
    for (auto it = state.tracks.begin(); it != state.tracks.end();) {
        if (state.frameIndex - it->lastFrameIndex > allowedFrameGap) {
            it = state.tracks.erase(it);
        } else {
            ++it;
        }
    }

    std::time_t currentTime = 0;
    const bool hasCurrentTime = parseTimestamp(timestamp, currentTime);

    std::vector<Impl::MatchCandidate> candidates;
    for (std::size_t detectionIndex = 0; detectionIndex < detections.size(); ++detectionIndex) {
        if (!isParkingDetection(frame, detectionIndex)) {
            continue;
        }
        for (std::size_t trackIndex = 0; trackIndex < state.tracks.size(); ++trackIndex) {
            const Impl::TrackState& track = state.tracks[trackIndex];
            if (state.frameIndex - track.lastFrameIndex > allowedFrameGap) {
                continue;
            }
            if (!state.canMatch(detections[detectionIndex], track, currentTime, hasCurrentTime)) {
                continue;
            }
            candidates.push_back({detectionIndex, trackIndex,
                                  state.matchCost(detections[detectionIndex], track)});
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const Impl::MatchCandidate& a,
                                                       const Impl::MatchCandidate& b) {
        if (std::abs(a.cost - b.cost) > 1e-9) {
            return a.cost < b.cost;
        }
        if (a.detectionIndex != b.detectionIndex) {
            return a.detectionIndex < b.detectionIndex;
        }
        return a.trackIndex < b.trackIndex;
    });

    TrackFrameResult frameResult;
    std::vector<bool> usedDetections(detections.size(), false);
    std::vector<bool> usedTracks(state.tracks.size(), false);
    std::vector<int> detectionTrack(detections.size(), 0);
    std::vector<bool> matchedDetection(detections.size(), false);

    for (const auto& candidate : candidates) {
        if (usedDetections[candidate.detectionIndex] || usedTracks[candidate.trackIndex]) {
            continue;
        }
        Impl::TrackState& track = state.tracks[candidate.trackIndex];
        const Detection& detection = detections[candidate.detectionIndex];
        track.observations.push_back({timestamp, filename, detection,
                                      frame.assignments[candidate.detectionIndex].zoneName});
        track.missed = 0;
        track.lastFrameIndex = state.frameIndex;
        usedDetections[candidate.detectionIndex] = true;
        usedTracks[candidate.trackIndex] = true;
        detectionTrack[candidate.detectionIndex] = track.id;
        matchedDetection[candidate.detectionIndex] = true;
        ++frameResult.matched;
    }

    for (std::size_t index = 0; index < state.tracks.size(); ++index) {
        if (!usedTracks[index]) {
            ++state.tracks[index].missed;
        }
    }

    for (std::size_t detectionIndex = 0; detectionIndex < detections.size(); ++detectionIndex) {
        if (!isParkingDetection(frame, detectionIndex) || usedDetections[detectionIndex]) {
            continue;
        }
        Impl::TrackState track;
        track.id = state.nextId++;
        track.classId = detections[detectionIndex].classId;
        track.lastFrameIndex = state.frameIndex;
        track.observations.push_back({timestamp, filename, detections[detectionIndex],
                                      frame.assignments[detectionIndex].zoneName});
        state.tracks.push_back(track);
        detectionTrack[detectionIndex] = track.id;
        ++frameResult.created;
    }

    for (std::size_t detectionIndex = 0; detectionIndex < detections.size(); ++detectionIndex) {
        if (!isParkingDetection(frame, detectionIndex)) {
            continue;
        }
        const int trackId = detectionTrack[detectionIndex];
        if (trackId == 0) {
            continue;
        }
        const auto found = std::find_if(state.tracks.begin(), state.tracks.end(),
                                        [trackId](const Impl::TrackState& value) { return value.id == trackId; });
        if (found == state.tracks.end()) {
            continue;
        }
        TrackRecord record;
        record.trackId = trackId;
        record.timestamp = timestamp;
        record.filename = filename;
        record.detection = detections[detectionIndex];
        record.zoneName = frame.assignments[detectionIndex].zoneName;
        record.matched = matchedDetection[detectionIndex];
        record.firstSeen = found->observations.front().timestamp;
        record.lastSeen = found->observations.back().timestamp;
        record.observationCount = found->observations.size();
        frameResult.records.push_back(record);
    }

    frameResult.active = static_cast<int>(state.tracks.size());
    return frameResult;
}

const TrackSettings& TrackTracker::settings() const {
    return impl_->settings;
}

int TrackTracker::tracksCreated() const {
    return impl_->nextId - 1;
}

std::size_t TrackTracker::activeTrackCount() const {
    return impl_->tracks.size();
}

}
