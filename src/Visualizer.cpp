#include "parking/Visualizer.hpp"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace parking {
namespace {

void putLabel(cv::Mat& image, const std::string& text, const cv::Point& origin,
              const cv::Scalar& color, double scale = 0.5) {
    cv::putText(image, text, origin, cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(0, 0, 0), 3, cv::LINE_AA);
    cv::putText(image, text, origin, cv::FONT_HERSHEY_SIMPLEX, scale, color, 1, cv::LINE_AA);
}

cv::Scalar detectionColor(ZoneHit hit) {
    switch (hit) {
        case ZoneHit::Parking:
            return cv::Scalar(60, 220, 80);
        case ZoneHit::Exclude:
            return cv::Scalar(60, 60, 240);
        case ZoneHit::Outside:
        default:
            return cv::Scalar(160, 160, 160);
    }
}

}

cv::Mat Visualizer::draw(const cv::Mat& image,
                         const std::vector<Detection>& detections,
                         const std::vector<Zone>& zones,
                         const FrameResult& result) {
    cv::Mat canvas;
    if (image.channels() == 1) {
        cv::cvtColor(image, canvas, cv::COLOR_GRAY2BGR);
    } else if (image.channels() == 4) {
        cv::cvtColor(image, canvas, cv::COLOR_BGRA2BGR);
    } else {
        canvas = image.clone();
    }

    for (const auto& zone : zones) {
        if (zone.points.size() < 3) {
            continue;
        }
        std::vector<cv::Point> points;
        for (const auto& point : zone.points) {
            const cv::Point2f pixel = ZoneManager::toPixels(point, canvas.size());
            points.emplace_back(cvRound(pixel.x), cvRound(pixel.y));
        }
        const cv::Scalar color = zone.type == ZoneType::Parking
                                     ? cv::Scalar(60, 220, 80)
                                     : cv::Scalar(70, 90, 240);
        cv::polylines(canvas, points, true, color, 2, cv::LINE_AA);
        putLabel(canvas, zone.name + " " + ZoneManager::typeToString(zone.type), points.front(), color, 0.55);
    }

    for (std::size_t index = 0; index < detections.size(); ++index) {
        const Detection& detection = detections[index];
        const ZoneHit hit = index < result.assignments.size() ? result.assignments[index].hit : ZoneHit::Outside;
        const cv::Scalar color = detectionColor(hit);
        cv::rectangle(canvas, detection.box, color, 2, cv::LINE_8);
        std::ostringstream label;
        label << className(detection.classId) << " " << std::fixed << std::setprecision(2)
              << detection.confidence;
        const cv::Point origin(detection.box.x, std::max(16, detection.box.y - 6));
        putLabel(canvas, label.str(), origin, color, 0.5);
    }

    std::ostringstream summary;
    summary << "parking=" << result.total << " excluded=" << result.excluded
            << " outside=" << result.outside;
    putLabel(canvas, summary.str(), cv::Point(16, 32), cv::Scalar(255, 255, 255), 0.75);

    int line = 1;
    for (const auto& item : result.parkingCounts) {
        putLabel(canvas, item.first + "=" + std::to_string(item.second),
                 cv::Point(16, 32 + 24 * line), cv::Scalar(120, 240, 120), 0.6);
        ++line;
    }
    return canvas;
}

}
