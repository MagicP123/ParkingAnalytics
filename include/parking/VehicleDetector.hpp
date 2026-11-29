#ifndef PARKING_VEHICLE_DETECTOR_HPP
#define PARKING_VEHICLE_DETECTOR_HPP

#include "parking/Config.hpp"

#include <opencv2/core.hpp>

#include <memory>
#include <string>
#include <vector>

namespace parking {

struct Detection {
    cv::Rect box;
    int classId = -1;
    float confidence = 0.0f;
    cv::Point2f bottomCenter;
};

struct LetterboxParams {
    float scale = 1.0f;
    int padX = 0;
    int padY = 0;
    cv::Size resized;
};

std::string className(int classId);

LetterboxParams computeLetterbox(const cv::Size& sourceSize, int inputSize);
cv::Point2f mapInputPointToSource(const cv::Point2f& point, const LetterboxParams& params);
std::vector<cv::Rect> makeTiles(const cv::Size& imageSize, int rows, int cols, double overlap);
std::vector<Detection> mergeDetections(const std::vector<Detection>& detections, double mergeIou);

class VehicleDetector {
public:
    explicit VehicleDetector(const DetectorSettings& settings);
    ~VehicleDetector();

    VehicleDetector(const VehicleDetector&) = delete;
    VehicleDetector& operator=(const VehicleDetector&) = delete;

    std::vector<Detection> detect(const cv::Mat& image);

    std::string modelInfo() const;
    int inputSize() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}

#endif
