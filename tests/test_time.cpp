#include "parking/ImageLoader.hpp"
#include "parking/TimeUtils.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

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

TEST(OutputLayout, MapsLooseFilesAndFoldersToModeMarkedOutput) {
    EXPECT_EQ(parking::markedOutputRelativePath("photo.jpg", "whole").generic_u8string(),
              "photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photo.jpg", "tiling").generic_u8string(),
              "photo_tiling_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photo.jpeg", "whole").generic_u8string(),
              "photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("folder/photo.jpg", "whole").generic_u8string(),
              "folder_whole_marked/photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("folder/photo.jpg", "tiling").generic_u8string(),
              "folder_tiling_marked/photo_tiling_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("folder/sub/photo.png", "whole").generic_u8string(),
              "folder_whole_marked/sub/photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("folder/2026-11-16_001_05_02_50.jpg", "tiling")
                  .generic_u8string(),
              "folder_tiling_marked/2026-11-16_001_05_02_50_tiling_marked.jpg");
}

TEST(OutputLayout, ReplacesExistingMarkedSuffixesWithoutStacking) {
    EXPECT_EQ(parking::markedOutputRelativePath("photo_marked.jpg", "whole").generic_u8string(),
              "photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photo_whole_marked.jpg", "whole").generic_u8string(),
              "photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photo_whole_marked.jpg", "tiling").generic_u8string(),
              "photo_tiling_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photos_marked/photo.jpg", "whole").generic_u8string(),
              "photos_whole_marked/photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photos_tiling_marked/photo.jpg", "whole")
                  .generic_u8string(),
              "photos_whole_marked/photo_whole_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photo.jpg", "Tiling").generic_u8string(),
              "photo_tiling_marked.jpg");
    EXPECT_EQ(parking::markedOutputRelativePath("photo.jpg", "").generic_u8string(),
              "photo_whole_marked.jpg");
}

TEST(OutputLayout, ImageLoaderKeepsRelativePathsForLooseFilesAndFolders) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("parking_layout_" + std::to_string(stamp));
    std::filesystem::create_directories(root / "input" / "batch" / "nested");
    std::filesystem::create_directories(root / "input" / "photos");
    std::filesystem::create_directories(root / "input" / "timestamped");
    {
        std::ofstream(root / "input" / "loose.jpg", std::ios::binary) << "x";
        std::ofstream(root / "input" / "photos" / "one.jpg", std::ios::binary) << "x";
        std::ofstream(root / "input" / "batch" / "nested" / "two.png", std::ios::binary) << "x";
        std::ofstream(root / "input" / "timestamped" / "2026-11-20_001_14_00_00.jpg",
                      std::ios::binary) << "x";
    }

    const auto entries = parking::ImageLoader(root / "input").list();
    ASSERT_EQ(entries.size(), 4u);
    std::vector<std::string> relativePaths;
    for (const auto& entry : entries) {
        relativePaths.push_back(entry.relativePath.generic_u8string());
    }
    std::sort(relativePaths.begin(), relativePaths.end());
    EXPECT_EQ(relativePaths,
              (std::vector<std::string>{"batch/nested/two.png", "loose.jpg", "photos/one.jpg",
                                        "timestamped/2026-11-20_001_14_00_00.jpg"}));
    const auto timestamped = std::find_if(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.filename.find("2026-11-20") != std::string::npos;
    });
    ASSERT_NE(timestamped, entries.end());
    EXPECT_TRUE(timestamped->captureTimeFromFilename);
    const auto fallback = std::find_if(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.filename == "loose.jpg";
    });
    ASSERT_NE(fallback, entries.end());
    EXPECT_FALSE(fallback->captureTimeFromFilename);

    std::error_code error;
    std::filesystem::remove_all(root, error);
}
