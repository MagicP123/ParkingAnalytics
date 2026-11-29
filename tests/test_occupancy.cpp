#include <gtest/gtest.h>

#include "parking/OccupancyAnalyzer.hpp"
#include "parking/VehicleDetector.hpp"

#include <opencv2/core.hpp>

using namespace parking;

namespace {

Detection makeDetection(int x, int y, int width, int height, int classId, float confidence) {
    Detection detection;
    detection.box = cv::Rect(x, y, width, height);
    detection.classId = classId;
    detection.confidence = confidence;
    detection.bottomCenter = cv::Point2f(static_cast<float>(x + width / 2), static_cast<float>(y + height));
    return detection;
}

}

TEST(OccupancyAnalyzerTest, CountsParkingExcludeAndOutside) {
    Zone parkingZone;
    parkingZone.name = "main";
    parkingZone.type = ZoneType::Parking;
    parkingZone.points = {
        cv::Point2f(0.0f, 0.0f), cv::Point2f(1.0f, 0.0f),
        cv::Point2f(1.0f, 1.0f), cv::Point2f(0.0f, 1.0f)
    };

    Zone excludeZone;
    excludeZone.name = "road";
    excludeZone.type = ZoneType::Exclude;
    excludeZone.points = {
        cv::Point2f(0.7f, 0.0f), cv::Point2f(0.9f, 0.0f),
        cv::Point2f(0.9f, 1.0f), cv::Point2f(0.7f, 1.0f)
    };

    std::vector<Detection> detections = {
        makeDetection(100, 100, 50, 100, 2, 0.9f),
        makeDetection(800, 100, 50, 100, 2, 0.8f),
        makeDetection(1100, 100, 50, 100, 2, 0.7f)
    };

    const FrameResult result = OccupancyAnalyzer().analyze("test.jpg", "20260101_120000", detections,
                                                           {parkingZone, excludeZone}, cv::Size(1000, 500));
    EXPECT_EQ(result.total, 1);
    EXPECT_EQ(result.excluded, 1);
    EXPECT_EQ(result.outside, 1);
    EXPECT_EQ(result.parkingCounts.at("main"), 1);
}

TEST(VehicleDetectorHelpersTest, LetterboxCoordinateTransform) {
    const LetterboxParams params = computeLetterbox(cv::Size(2592, 1520), 640);
    const cv::Point2f source = mapInputPointToSource(cv::Point2f(320.0f, 320.0f), params);

    EXPECT_NEAR(source.x, 1296.0f, 2.0f);
    EXPECT_NEAR(source.y, 760.0f, 2.0f);
}

TEST(VehicleDetectorHelpersTest, MergeDuplicatesButKeepNeighbors) {
    std::vector<Detection> detections = {
        makeDetection(0, 0, 40, 40, 2, 0.80f),
        makeDetection(0, 0, 40, 40, 2, 0.95f),
        makeDetection(45, 0, 40, 40, 2, 0.75f),
        makeDetection(0, 0, 40, 40, 5, 0.70f)
    };

    const std::vector<Detection> merged = mergeDetections(detections, 0.70);
    ASSERT_EQ(merged.size(), 3u);
    EXPECT_FLOAT_EQ(merged[0].confidence, 0.95f);
}

TEST(VehicleDetectorHelpersTest, TilesCoverImage) {
    const std::vector<cv::Rect> tiles = makeTiles(cv::Size(2592, 1520), 2, 2, 0.25);
    ASSERT_EQ(tiles.size(), 4u);
    for (const auto& tile : tiles) {
        EXPECT_GT(tile.width, 0);
        EXPECT_GT(tile.height, 0);
        EXPECT_LE(tile.x, 2592 - tile.width);
        EXPECT_LE(tile.y, 1520 - tile.height);
    }
}
