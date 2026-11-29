#ifndef PARKING_VISUALIZER_HPP
#define PARKING_VISUALIZER_HPP

#include "parking/OccupancyAnalyzer.hpp"
#include "parking/VehicleDetector.hpp"
#include "parking/ZoneManager.hpp"

#include <opencv2/core.hpp>

namespace parking {

class Visualizer {
public:
    static cv::Mat draw(const cv::Mat& image,
                        const std::vector<Detection>& detections,
                        const std::vector<Zone>& zones,
                        const FrameResult& result);
};

}

#endif
