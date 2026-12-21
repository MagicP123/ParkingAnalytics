#include "parking/ImageLoader.hpp"
#include "parking/TimeUtils.hpp"

#include <gtest/gtest.h>

#include <filesystem>

namespace {

std::time_t local(int year, int month, int day, int hour, int minute, int second) {
    return parking::makeLocalTime(year, month, day, hour, minute, second);
}

}  // namespace

TEST(TimeUtils, ParsesCaptureTimeFromVariousFilenames) {
    const std::time_t expected = local(2026, 11, 16, 5, 2, 50);

    const auto withFrameIndex = parking::parseCaptureTime("2026-11-16_001_05_02_50.jpg");
    ASSERT_TRUE(withFrameIndex.has_value());
    EXPECT_EQ(*withFrameIndex, expected);

    const auto plain = parking::parseCaptureTime("2026-11-16_05_02_50.jpg");
    ASSERT_TRUE(plain.has_value());
    EXPECT_EQ(*plain, expected);

    const auto compact = parking::parseCaptureTime("20261116_050250.jpg");
    ASSERT_TRUE(compact.has_value());
    EXPECT_EQ(*compact, expected);

    const auto nested = parking::parseCaptureTime("2026-11-16T05:02:50.png");
    ASSERT_TRUE(nested.has_value());
    EXPECT_EQ(*nested, expected);
}

TEST(TimeUtils, RejectsImpossibleDatesAndTimes) {
    EXPECT_FALSE(parking::parseCaptureTime("2026-13-16_05_02_50.jpg").has_value());
    EXPECT_FALSE(parking::parseCaptureTime("2026-02-30_05_02_50.jpg").has_value());
    EXPECT_FALSE(parking::parseCaptureTime("2026-11-16_25_02_50.jpg").has_value());
    EXPECT_FALSE(parking::parseCaptureTime("no_date_here.jpg").has_value());
}

TEST(TimeUtils, ImageLoaderTimestampUsesCaptureTimeNotFrameIndex) {
    const std::filesystem::path path("2026-11-16_001_05_02_50.jpg");
    EXPECT_EQ(parking::ImageLoader::timestamp(path), "20261116_050250");
}

TEST(TimeUtils, ParsesLegacyTimestampText) {
    const auto compact = parking::parseTimestampText("20261116_050250");
    ASSERT_TRUE(compact.has_value());
    EXPECT_EQ(*compact, local(2026, 11, 16, 5, 2, 50));

    const auto iso = parking::parseTimestampText("2026-11-16 05:02:50");
    ASSERT_TRUE(iso.has_value());
    EXPECT_EQ(*iso, compact);
    EXPECT_FALSE(parking::parseTimestampText("garbage").has_value());
}

TEST(TimeUtils, FloorAndArithmeticHelpers) {
    const std::time_t t = local(2026, 11, 16, 5, 27, 50);
    EXPECT_EQ(parking::floorToBin(t, 10), local(2026, 11, 16, 5, 20, 0));
    EXPECT_EQ(parking::addMinutes(t, 15), local(2026, 11, 16, 5, 42, 50));
    EXPECT_EQ(parking::hourOfDay(t), 5);
    EXPECT_EQ(parking::minuteOfDay(t), 5 * 60 + 27);
    EXPECT_EQ(parking::dayOfWeek(local(2026, 11, 16, 12, 0, 0)), 1);  // Monday
    EXPECT_TRUE(parking::sameDay(t, local(2026, 11, 16, 23, 59, 0)));
    EXPECT_FALSE(parking::sameDay(t, parking::addDays(t, 1)));
    EXPECT_EQ(parking::formatCompact(t), "20261116_052750");
}
