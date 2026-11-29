#include <gtest/gtest.h>

#include "parking/ZoneManager.hpp"

#include <opencv2/core.hpp>

using namespace parking;

TEST(ZoneManagerTest, PointInsidePolygon) {
    const std::vector<cv::Point2f> polygon = {
        cv::Point2f(0.1f, 0.1f),
        cv::Point2f(0.9f, 0.1f),
        cv::Point2f(0.8f, 0.8f),
        cv::Point2f(0.2f, 0.8f)
    };

    EXPECT_TRUE(ZoneManager::pointInPolygon(cv::Point2f(0.5f, 0.5f), polygon));
    EXPECT_FALSE(ZoneManager::pointInPolygon(cv::Point2f(0.95f, 0.5f), polygon));
}

TEST(ZoneManagerTest, ExcludeZoneHasPriority) {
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
        cv::Point2f(0.4f, 0.0f), cv::Point2f(0.6f, 0.0f),
        cv::Point2f(0.6f, 1.0f), cv::Point2f(0.4f, 1.0f)
    };

    ZoneManager manager({parkingZone, excludeZone});
    EXPECT_EQ(manager.classify(cv::Point2f(0.5f, 0.5f)).hit, ZoneHit::Exclude);
    EXPECT_EQ(manager.classify(cv::Point2f(0.2f, 0.5f)).hit, ZoneHit::Parking);
    EXPECT_EQ(manager.classify(cv::Point2f(1.1f, 1.1f)).hit, ZoneHit::Outside);
}

TEST(ZoneManagerTest, NormalizedConversionRoundTrip) {
    const cv::Size imageSize(2592, 1520);
    const cv::Point2f pixel(1296.0f, 760.0f);
    const cv::Point2f normalized = ZoneManager::toNormalized(pixel, imageSize);
    const cv::Point2f restored = ZoneManager::toPixels(normalized, imageSize);

    EXPECT_NEAR(normalized.x, 0.5f, 1e-6f);
    EXPECT_NEAR(normalized.y, 0.5f, 1e-6f);
    EXPECT_NEAR(restored.x, pixel.x, 1e-3f);
    EXPECT_NEAR(restored.y, pixel.y, 1e-3f);
}
