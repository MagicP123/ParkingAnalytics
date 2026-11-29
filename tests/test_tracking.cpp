#include <gtest/gtest.h>

#include "parking/TrackTracker.hpp"

#include <opencv2/core.hpp>

using namespace parking;

namespace {

Detection makeDetection(int x, int y, int width, int height, int classId = 2) {
    Detection detection;
    detection.box = cv::Rect(x, y, width, height);
    detection.classId = classId;
    detection.confidence = 0.9f;
    detection.bottomCenter = cv::Point2f(static_cast<float>(x + width / 2), static_cast<float>(y + height));
    return detection;
}

FrameResult makeFrame(const std::vector<Detection>& detections,
                      const std::string& zoneName = "zone_1") {
    FrameResult frame;
    for (std::size_t index = 0; index < detections.size(); ++index) {
        frame.assignments.push_back({ZoneHit::Parking, zoneName});
    }
    frame.total = static_cast<int>(detections.size());
    return frame;
}

FrameResult makeFrameWithHits(const std::vector<Detection>& detections,
                              const std::vector<ZoneHit>& hits) {
    FrameResult frame;
    for (std::size_t index = 0; index < detections.size(); ++index) {
        frame.assignments.push_back({hits[index % hits.size()], "zone_1"});
    }
    return frame;
}

}

TEST(TrackTrackerTest, KeepsIdAfterSmallMovement) {
    TrackTracker tracker;
    const auto first = tracker.update("a.jpg", "20260101_120000",
                                      {makeDetection(100, 100, 40, 30)}, makeFrame({{makeDetection(100, 100, 40, 30)}}));
    ASSERT_EQ(first.records.size(), 1u);
    const int id = first.records[0].trackId;

    const auto second = tracker.update("b.jpg", "20260101_120100",
                                       {makeDetection(105, 102, 42, 31)}, makeFrame({{makeDetection(105, 102, 42, 31)}}));
    ASSERT_EQ(second.records.size(), 1u);
    EXPECT_EQ(second.records[0].trackId, id);
    EXPECT_TRUE(second.records[0].matched);
    EXPECT_EQ(second.matched, 1);
    EXPECT_EQ(second.created, 0);
}

TEST(TrackTrackerTest, CreatesIdForNewCar) {
    TrackTracker tracker;
    const auto first = tracker.update("a.jpg", "20260101_120000",
                                      {makeDetection(100, 100, 40, 30)}, makeFrame({{makeDetection(100, 100, 40, 30)}}));
    ASSERT_EQ(first.records.size(), 1u);
    const int id = first.records[0].trackId;

    const std::vector<Detection> detections = {
        makeDetection(105, 102, 42, 31),
        makeDetection(500, 100, 40, 30)
    };
    const auto second = tracker.update("b.jpg", "20260101_120100", detections, makeFrame(detections));
    ASSERT_EQ(second.records.size(), 2u);
    EXPECT_EQ(second.records[0].trackId, id);
    EXPECT_NE(second.records[1].trackId, id);
    EXPECT_FALSE(second.records[1].matched);
    EXPECT_EQ(second.created, 1);
}

TEST(TrackTrackerTest, SeparatesTwoNeighborCars) {
    TrackTracker tracker;
    const auto first = tracker.update("a.jpg", "20260101_120000",
                                      {makeDetection(100, 100, 40, 30)}, makeFrame({{makeDetection(100, 100, 40, 30)}}));
    ASSERT_EQ(first.records.size(), 1u);
    const int id = first.records[0].trackId;

    const std::vector<Detection> detections = {
        makeDetection(100, 100, 40, 30),
        makeDetection(145, 100, 40, 30)
    };
    const auto second = tracker.update("b.jpg", "20260101_120100", detections, makeFrame(detections));
    ASSERT_EQ(second.records.size(), 2u);
    EXPECT_EQ(second.records[0].trackId, id);
    EXPECT_NE(second.records[1].trackId, id);
    EXPECT_EQ(second.created, 1);
}

TEST(TrackTrackerTest, KeepsIdAfterOneMissedFrame) {
    TrackTracker tracker;
    const auto first = tracker.update("a.jpg", "20260101_120000",
                                      {makeDetection(100, 100, 40, 30)}, makeFrame({{makeDetection(100, 100, 40, 30)}}));
    ASSERT_EQ(first.records.size(), 1u);
    const int id = first.records[0].trackId;

    const auto missed = tracker.update("b.jpg", "20260101_120100", {}, FrameResult{});
    EXPECT_TRUE(missed.records.empty());

    const auto second = tracker.update("c.jpg", "20260101_120200",
                                       {makeDetection(103, 101, 41, 30)}, makeFrame({{makeDetection(103, 101, 41, 30)}}));
    ASSERT_EQ(second.records.size(), 1u);
    EXPECT_EQ(second.records[0].trackId, id);
    EXPECT_TRUE(second.records[0].matched);
    EXPECT_EQ(second.records[0].firstSeen, "20260101_120000");
    EXPECT_EQ(second.records[0].lastSeen, "20260101_120200");
    EXPECT_EQ(second.records[0].observationCount, 2u);
    EXPECT_EQ(tracker.tracksCreated(), 1);
}

TEST(TrackTrackerTest, DoesNotMatchDifferentClasses) {
    TrackTracker tracker;
    const auto first = tracker.update("a.jpg", "20260101_120000",
                                      {makeDetection(100, 100, 40, 30, 2)}, makeFrame({{makeDetection(100, 100, 40, 30, 2)}}));
    ASSERT_EQ(first.records.size(), 1u);

    const auto second = tracker.update("b.jpg", "20260101_120100",
                                       {makeDetection(100, 100, 40, 30, 5)}, makeFrame({{makeDetection(100, 100, 40, 30, 5)}}));
    ASSERT_EQ(second.records.size(), 1u);
    EXPECT_NE(second.records[0].trackId, first.records[0].trackId);
    EXPECT_FALSE(second.records[0].matched);
}

TEST(TrackTrackerTest, HandlesEmptyDetections) {
    TrackTracker tracker;
    const auto result = tracker.update("empty.jpg", "20260101_120000", {}, FrameResult{});
    EXPECT_TRUE(result.records.empty());
    EXPECT_EQ(result.matched, 0);
    EXPECT_EQ(result.created, 0);
    EXPECT_EQ(result.active, 0);
}

TEST(TrackTrackerTest, LargeTimeGapCreatesNewId) {
    TrackTracker tracker;
    const auto first = tracker.update("a.jpg", "20260101_120000",
                                      {makeDetection(100, 100, 40, 30)}, makeFrame({{makeDetection(100, 100, 40, 30)}}));
    ASSERT_EQ(first.records.size(), 1u);

    const auto second = tracker.update("b.jpg", "20260101_130000",
                                       {makeDetection(100, 100, 40, 30)}, makeFrame({{makeDetection(100, 100, 40, 30)}}));
    ASSERT_EQ(second.records.size(), 1u);
    EXPECT_NE(second.records[0].trackId, first.records[0].trackId);
    EXPECT_FALSE(second.records[0].matched);
}

TEST(TrackTrackerTest, IgnoresExcludeAndOutsideDetections) {
    TrackTracker tracker;
    const std::vector<Detection> detections = {
        makeDetection(100, 100, 40, 30),
        makeDetection(200, 100, 40, 30),
        makeDetection(300, 100, 40, 30)
    };
    const FrameResult frame = makeFrameWithHits(detections, {ZoneHit::Parking, ZoneHit::Exclude, ZoneHit::Outside});
    const auto result = tracker.update("a.jpg", "20260101_120000", detections, frame);

    ASSERT_EQ(result.records.size(), 1u);
    EXPECT_EQ(result.records[0].zoneName, "zone_1");
    EXPECT_EQ(tracker.tracksCreated(), 1);
}
