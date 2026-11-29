#ifndef PARKING_OCCUPANCY_ANALYZER_HPP
#define PARKING_OCCUPANCY_ANALYZER_HPP

#include "parking/VehicleDetector.hpp"
#include "parking/ZoneManager.hpp"

#include <map>
#include <string>
#include <vector>

namespace parking {

struct FrameResult {
    std::string timestamp;
    std::string filename;
    std::map<std::string, int> parkingCounts;
    std::vector<ZoneAssignment> assignments;
    int total = 0;
    int excluded = 0;
    int outside = 0;
};

class OccupancyAnalyzer {
public:
    FrameResult analyze(const std::string& filename,
                        const std::string& timestamp,
                        const std::vector<Detection>& detections,
                        const std::vector<Zone>& zones,
                        const cv::Size& imageSize) const;
};

}

#endif
