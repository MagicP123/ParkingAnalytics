#include <gtest/gtest.h>

#include "parking/OccupancyAnalyzer.hpp"
#include "parking/VehicleDetector.hpp"
#include "parking/Visualizer.hpp"

#include <opencv2/core.hpp>

#include <utility>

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

Detection detectionInTile(const cv::Rect& tile, int x, int y, int width, int height, float confidence) {
    Detection detection = makeDetection(tile.x + x, tile.y + y, width, height, 2, confidence);
    return detection;
}

bool sameRect(const cv::Rect& a, const cv::Rect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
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

TEST(VehicleDetectorHelpersTest, TilesAreDistinctAndStayInsideImage) {
    const std::vector<cv::Size> sizes = {cv::Size(2592, 1520), cv::Size(1000, 500), cv::Size(640, 480)};
    const std::vector<std::pair<int, int>> grids = {{1, 1}, {2, 2}, {3, 2}, {2, 3}};
    const std::vector<double> overlaps = {0.0, 0.25, 0.5, 0.75};

    for (const cv::Size& size : sizes) {
        for (const auto& grid : grids) {
            for (double overlap : overlaps) {
                const std::vector<cv::Rect> tiles = makeTiles(size, grid.first, grid.second, overlap);
                ASSERT_EQ(tiles.size(), static_cast<std::size_t>(grid.first * grid.second));

                for (const auto& tile : tiles) {
                    EXPECT_GT(tile.width, 0);
                    EXPECT_GT(tile.height, 0);
                    EXPECT_LE(tile.x, size.width - tile.width);
                    EXPECT_LE(tile.y, size.height - tile.height);
                }

                for (std::size_t i = 0; i < tiles.size(); ++i) {
                    for (std::size_t j = i + 1; j < tiles.size(); ++j) {
                        EXPECT_FALSE(sameRect(tiles[i], tiles[j]));
                    }
                }
            }
        }
    }
}

TEST(VehicleDetectorHelpersTest, TileOverlapMatchesConfiguredFraction) {
    const cv::Size imageSize(2592, 1520);
    const std::vector<cv::Rect> tiles = makeTiles(imageSize, 2, 2, 0.25);
    ASSERT_EQ(tiles.size(), 4u);

    const int horizontalOverlap = tiles[0].x + tiles[0].width - tiles[1].x;
    const int verticalOverlap = tiles[0].y + tiles[0].height - tiles[2].y;
    EXPECT_NEAR(static_cast<double>(horizontalOverlap) / tiles[0].width, 0.25, 0.02);
    EXPECT_NEAR(static_cast<double>(verticalOverlap) / tiles[0].height, 0.25, 0.02);
    EXPECT_LT(tiles[0].width, imageSize.width);
    EXPECT_LT(tiles[0].height, imageSize.height);
}

TEST(VehicleDetectorHelpersTest, MergeWorksAfterTileOffset) {
    const std::vector<cv::Rect> tiles = makeTiles(cv::Size(2592, 1520), 2, 2, 0.25);
    ASSERT_GE(tiles.size(), 2u);

    const int sharedX = tiles[1].x + 20;
    std::vector<Detection> detections = {
        detectionInTile(tiles[0], sharedX, 10, 40, 40, 0.90f),
        detectionInTile(tiles[1], 20, 10, 40, 40, 0.80f),
        detectionInTile(tiles[1], 120, 10, 40, 40, 0.70f)
    };
    EXPECT_TRUE(sameRect(detections[0].box, detections[1].box));

    const std::vector<Detection> merged = mergeDetections(detections, 0.70);
    ASSERT_EQ(merged.size(), 2u);
    EXPECT_FLOAT_EQ(merged[0].confidence, 0.90f);
    EXPECT_FALSE(sameRect(merged[0].box, merged[1].box));
}

TEST(VehicleDetectorHelpersTest, MergeHandlesClippedDuplicatesWithoutMergingNeighbors) {
    std::vector<Detection> detections = {
        makeDetection(0, 0, 20, 40, 2, 0.90f),
        makeDetection(0, 0, 40, 40, 2, 0.80f),
        makeDetection(20, 0, 40, 40, 2, 0.70f)
    };

    const std::vector<Detection> merged = mergeDetections(detections, 0.50);
    ASSERT_EQ(merged.size(), 2u);
    EXPECT_FLOAT_EQ(merged[0].confidence, 0.90f);
    EXPECT_FLOAT_EQ(merged[1].confidence, 0.70f);
}

TEST(OccupancyAnalyzerTest, StoresAssignmentForEachDetection) {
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

    const std::vector<Detection> detections = {
        makeDetection(100, 100, 50, 100, 2, 0.9f),
        makeDetection(800, 100, 50, 100, 2, 0.8f),
        makeDetection(1100, 100, 50, 100, 2, 0.7f)
    };

    const FrameResult result = OccupancyAnalyzer().analyze("test.jpg", "20260101_120000", detections,
                                                           {parkingZone, excludeZone}, cv::Size(1000, 500));
    ASSERT_EQ(result.assignments.size(), detections.size());
    EXPECT_EQ(result.assignments[0].hit, ZoneHit::Parking);
    EXPECT_EQ(result.assignments[0].zoneName, "main");
    EXPECT_EQ(result.assignments[1].hit, ZoneHit::Exclude);
    EXPECT_EQ(result.assignments[1].zoneName, "road");
    EXPECT_EQ(result.assignments[2].hit, ZoneHit::Outside);
}

TEST(VisualizerTest, BboxColorFollowsZoneAssignment) {
    const cv::Mat image(200, 200, CV_8UC3, cv::Scalar(255, 255, 255));
    const Detection detection = makeDetection(50, 80, 40, 20, 2, 0.9f);

    auto pixelFor = [&](ZoneHit hit) {
        FrameResult result;
        result.assignments.push_back({hit, ""});
        const cv::Mat rendered = Visualizer::draw(image, {detection}, {}, result);
        return rendered.at<cv::Vec3b>(81, 55);
    };

    const cv::Vec3b parking = pixelFor(ZoneHit::Parking);
    EXPECT_NEAR(static_cast<int>(parking[0]), 60, 10);
    EXPECT_NEAR(static_cast<int>(parking[1]), 220, 10);
    EXPECT_NEAR(static_cast<int>(parking[2]), 80, 10);

    const cv::Vec3b exclude = pixelFor(ZoneHit::Exclude);
    EXPECT_NEAR(static_cast<int>(exclude[0]), 60, 10);
    EXPECT_NEAR(static_cast<int>(exclude[1]), 60, 10);
    EXPECT_NEAR(static_cast<int>(exclude[2]), 240, 10);

    const cv::Vec3b outside = pixelFor(ZoneHit::Outside);
    EXPECT_NEAR(static_cast<int>(outside[0]), 160, 10);
    EXPECT_NEAR(static_cast<int>(outside[1]), 160, 10);
    EXPECT_NEAR(static_cast<int>(outside[2]), 160, 10);
}
