#include "parking/OccupancyAnalyzer.hpp"

namespace parking {

FrameResult OccupancyAnalyzer::analyze(const std::string& filename,
                                       const std::string& timestamp,
                                       const std::vector<Detection>& detections,
                                       const std::vector<Zone>& zones,
                                       const cv::Size& imageSize) const {
    ZoneManager manager(zones);
    FrameResult result;
    result.filename = filename;
    result.timestamp = timestamp;

    for (const auto& detection : detections) {
        const cv::Point2f normalized = ZoneManager::toNormalized(detection.bottomCenter, imageSize);
        const ZoneAssignment assignment = manager.classify(normalized);
        result.assignments.push_back(assignment);
        if (assignment.hit == ZoneHit::Exclude) {
            ++result.excluded;
        } else if (assignment.hit == ZoneHit::Outside) {
            ++result.outside;
        } else {
            ++result.parkingCounts[assignment.zoneName];
            ++result.total;
        }
    }
    return result;
}

}
