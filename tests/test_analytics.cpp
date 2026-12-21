#include "parking/Analytics.hpp"
#include "parking/Forecast.hpp"
#include "parking/TimeUtils.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <string>
#include <vector>

namespace {

parking::FrameObservation syntheticObservation(std::time_t time, double total, double zone1) {
    parking::FrameObservation observation;
    observation.imageName = "frame_" + std::to_string(time) + ".jpg";
    observation.capturedEpoch = time;
    observation.capturedAt = parking::formatIso(time);
    observation.total = static_cast<int>(std::lround(total));
    observation.zoneCounts = {{"zone_1", static_cast<int>(std::lround(zone1))},
                              {"zone_2", static_cast<int>(std::lround(total - zone1))}};
    observation.meanConfidence = 0.85;
    observation.qualityFlags = "synthetic";
    return observation;
}

parking::AppSettings testSettings() {
    parking::AppSettings settings;
    settings.capacity.total = 100.0;
    settings.capacity.zones = {{"zone_1", 80.0}, {"zone_2", 20.0}};
    settings.forecast.binMinutes = 10;
    settings.forecast.seasonalPeriod = 144;
    settings.forecast.minHistoryBins = 216;
    settings.forecast.maxHorizonDays = 14;
    settings.forecast.shortHorizonHours = 4;
    settings.forecast.backtestStepMinutes = 60;
    settings.forecast.sarimaEnabled = true;
    return settings;
}

std::vector<parking::FrameObservation> syntheticHistory(int days, int startWeekdayOffset = 0) {
    // Monday 2026-11-16 00:00 local, plus optional day offset.
    const std::time_t start = parking::addDays(
        parking::makeLocalTime(2026, 11, 16, 0, 0, 0), startWeekdayOffset);
    std::vector<parking::FrameObservation> observations;
    for (int minute = 0; minute < days * 24 * 60; minute += 10) {
        const std::time_t time = parking::addMinutes(start, minute);
        const int hour = parking::hourOfDay(time);
        const int dow = parking::dayOfWeek(time);
        const double daytime = std::sin((static_cast<double>(hour) - 6.0) / 24.0 * 2.0 * 3.14159265);
        double level = 45.0 + 35.0 * daytime;
        if (hour < 5 || hour >= 23) {
            level *= 0.25;
        }
        if (dow == 0 || dow == 6) {
            level *= 0.6;
        }
        if (dow >= 1 && dow <= 5) {
            level *= 1.05;
        }
        level = std::max(0.0, level);
        observations.push_back(syntheticObservation(time, level, level * 0.8));
    }
    return observations;
}

}  // namespace

TEST(Analytics, BuildsBinsAndSummarizesByTimeOfDay) {
    const auto observations = syntheticHistory(3);
    const auto bins = parking::Analytics::buildBins(observations, 10);
    ASSERT_EQ(bins.size(), 3u * 144u);
    EXPECT_EQ(bins.front().frames, 1);

    const auto summary = parking::Analytics::summarize(bins, 100.0);
    EXPECT_EQ(summary.bins, 432);
    EXPECT_GT(summary.mean, 10.0);
    EXPECT_LT(summary.mean, 80.0);
    EXPECT_GE(summary.maximum, summary.mean);
    EXPECT_LE(summary.minimum, summary.mean);
    EXPECT_GT(summary.busiestHour, 8);
    EXPECT_LT(summary.busiestHour, 22);

    const auto hours = parking::Analytics::byHour(bins);
    ASSERT_EQ(hours.size(), 24u);
    const auto weekend = parking::Analytics::byWeekday(bins);
    EXPECT_TRUE(weekend.size() <= 7u);
}

TEST(Analytics, AggregatesFramesInsideBinByAverage) {
    const std::time_t t = parking::makeLocalTime(2026, 11, 16, 10, 3, 0);
    std::vector<parking::FrameObservation> observations;
    observations.push_back(syntheticObservation(t, 10, 8));
    observations.push_back(syntheticObservation(parking::addMinutes(t, 2), 20, 16));
    const auto bins = parking::Analytics::buildBins(observations, 10);
    ASSERT_EQ(bins.size(), 1u);
    EXPECT_EQ(bins[0].frames, 2);
    EXPECT_DOUBLE_EQ(bins[0].total, 15.0);
    EXPECT_DOUBLE_EQ(bins[0].zones.at("zone_1"), 12.0);
}

TEST(Analytics, ZoneStatsRespectCapacityAndShares) {
    const auto observations = syntheticHistory(2);
    const auto settings = testSettings();
    const auto zones = parking::Analytics::zoneStats(observations, settings, 10);
    ASSERT_FALSE(zones.empty());
    double shareSum = 0.0;
    for (const auto& zone : zones) {
        EXPECT_GT(zone.mean, 0.0);
        shareSum += zone.sharePercent;
        EXPECT_GT(zone.occupancyPercent, 0.0);
    }
    EXPECT_NEAR(shareSum, 100.0, 1.0);
}

TEST(Analytics, ComparePeriodsAndQualityWarnings) {
    const auto observations = syntheticHistory(5);  // Mon-Fri only
    const auto settings = testSettings();
    const std::time_t start = observations.front().capturedEpoch;
    const auto comparison = parking::Analytics::comparePeriods(
        observations, start, start + 6 * 3600 - 1, start + 12 * 3600,
        start + 18 * 3600 - 1, settings);
    EXPECT_EQ(comparison.first.summary.bins, 36);
    EXPECT_EQ(comparison.second.summary.bins, 36);
    EXPECT_GT(comparison.meanDelta, 0.0);
    EXPECT_GT(comparison.percentDelta, 0.0);

    const auto quality = parking::Analytics::assessQuality(observations, settings, 1);
    EXPECT_EQ(quality.totalFrames, static_cast<int>(observations.size()));
    EXPECT_EQ(quality.weekendFrames, 0);
    bool hasWeekendWarning = false;
    for (const auto& issue : quality.issues) {
        if (issue.code == "weekends") {
            hasWeekendWarning = true;
        }
    }
    EXPECT_TRUE(hasWeekendWarning);
}

TEST(Analytics, DetectsGapsAndIncompleteDays) {
    auto observations = syntheticHistory(3);
    // Remove a 6-hour block from the middle of day 2.
    const std::time_t cutStart = observations[0].capturedEpoch + 86400 + 6 * 3600;
    const std::time_t cutEnd = cutStart + 6 * 3600;
    observations.erase(
        std::remove_if(observations.begin(), observations.end(),
                       [&](const parking::FrameObservation& item) {
                           return item.capturedEpoch >= cutStart && item.capturedEpoch < cutEnd;
                       }),
        observations.end());
    const auto quality = parking::Analytics::assessQuality(observations, testSettings(), 1);
    EXPECT_GE(quality.gaps, 1);
    EXPECT_GE(quality.incompleteDays, 1);
    EXPECT_LT(quality.coveragePercent, 100.0);
}

TEST(Forecast, PointForecastUsesHistoryAndReportsUncertainty) {
    // Include a weekend so weekday factors and weekend warnings are exercised.
    const auto observations = syntheticHistory(8);
    const auto settings = testSettings();
    const auto origin = observations.back().capturedEpoch;
    const std::time_t target = parking::addMinutes(origin, 60);

    parking::ForecastEngine engine(settings);
    const auto result = engine.forecastPoint(observations, "", target);
    ASSERT_TRUE(result.ok) << result.message;
    EXPECT_EQ(result.mode, "point");
    EXPECT_GT(result.value, 0.0);
    EXPECT_GE(result.lower, 0.0);
    EXPECT_GT(result.upper, result.lower);
    EXPECT_FALSE(result.method.empty());
    EXPECT_GT(result.occupancyPercent, 0.0);
    EXPECT_FALSE(result.scores.empty());
    EXPECT_FALSE(result.zoneValues.empty());
    EXPECT_TRUE(result.zoneValues.count("zone_1") == 1);
    EXPECT_TRUE(result.reliability == "high" || result.reliability == "medium" ||
                result.reliability == "low");
    EXPECT_GT(result.historyBins, 0);

    bool hasSarima = false;
    for (const auto& score : result.scores) {
        if (score.method == "sarima" && score.samples > 0) {
            hasSarima = true;
            EXPECT_TRUE(std::isfinite(score.mae));
            EXPECT_LT(score.mae, 50.0);
        }
    }
    EXPECT_TRUE(hasSarima);
}

TEST(Forecast, PointForecastRejectsPastAndTooFarTargets) {
    const auto observations = syntheticHistory(3);
    const auto settings = testSettings();
    const auto origin = observations.back().capturedEpoch;
    parking::ForecastEngine engine(settings);

    const auto past = engine.forecastPoint(observations, "", origin - 3600);
    EXPECT_FALSE(past.ok);
    EXPECT_EQ(past.status, "insufficient");

    const auto farFuture =
        engine.forecastPoint(observations, "", origin + (settings.forecast.maxHorizonDays + 1) * 86400);
    EXPECT_FALSE(farFuture.ok);
    EXPECT_EQ(farFuture.status, "limited");
    EXPECT_FALSE(farFuture.message.empty());
}

TEST(Forecast, EmptyHistoryIsInsufficient) {
    const auto settings = testSettings();
    parking::ForecastEngine engine(settings);
    const auto result = engine.forecastPoint({}, "", parking::now() + 3600);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.status, "insufficient");
    const auto week = engine.forecastWeek({}, "", parking::now());
    EXPECT_FALSE(week.ok);
    EXPECT_EQ(week.status, "insufficient");
}

TEST(Forecast, WeeklyForecastProducesSevenDaysAndWarnsAboutWeekends) {
    // History Mon-Fri only; forecast starts on Saturday.
    const auto observations = syntheticHistory(5);
    const auto settings = testSettings();
    const auto lastDay = parking::dayStart(observations.back().capturedEpoch);
    const std::time_t startDay = parking::addDays(lastDay, 1);

    parking::ForecastEngine engine(settings);
    const auto result = engine.forecastWeek(observations, "", startDay);
    ASSERT_TRUE(result.ok) << result.message;
    EXPECT_EQ(result.mode, "daily");
    ASSERT_EQ(result.daily.size(), 7u);
    ASSERT_EQ(result.hourly.size(), 7u * 24u);
    for (const auto& day : result.daily) {
        EXPECT_GT(day.value, 0.0);
        EXPECT_GE(day.lower, 0.0);
        EXPECT_GT(day.upper, day.lower);
        EXPECT_GT(day.occupancyPercent, 0.0);
        EXPECT_GE(day.busiestHour, 0);
        EXPECT_LE(day.busiestHour, 23);
        EXPECT_TRUE(day.reliability == "high" || day.reliability == "medium" ||
                    day.reliability == "low");
    }
    // Saturday/Sunday are not learned from a Mon-Fri history.
    EXPECT_FALSE(result.daily[0].weekdayKnown);
    EXPECT_FALSE(result.daily[1].weekdayKnown);
    EXPECT_EQ(result.daily[0].reliability, "low");
    EXPECT_FALSE(result.warnings.empty());
    bool weekendWarning = false;
    for (const auto& warning : result.warnings) {
        if (warning.find("выходн") != std::string::npos) {
            weekendWarning = true;
        }
    }
    EXPECT_TRUE(weekendWarning);
    // Not a flat copy of the mean: the hourly profile varies through the week.
    double minHour = result.hourly.front().value;
    double maxHour = result.hourly.front().value;
    for (const auto& point : result.hourly) {
        minHour = std::min(minHour, point.value);
        maxHour = std::max(maxHour, point.value);
    }
    EXPECT_GT(maxHour - minHour, 5.0);
    EXPECT_FALSE(result.daily[0].zoneMean.empty());
}

TEST(Forecast, WeeklyForecastUsesWeekdayPatternNotCopyOfMean) {
    // History of Mon-Sun where every weekday has a distinct level.
    const auto observations = syntheticHistory(14);
    const auto settings = testSettings();
    const auto lastDay = parking::dayStart(observations.back().capturedEpoch);
    const std::time_t startDay = parking::addDays(lastDay, 1);

    parking::ForecastEngine engine(settings);
    const auto result = engine.forecastWeek(observations, "zone_1", startDay);
    ASSERT_TRUE(result.ok) << result.message;
    ASSERT_EQ(result.daily.size(), 7u);
    double minDay = result.daily.front().value;
    double maxDay = result.daily.front().value;
    for (const auto& day : result.daily) {
        EXPECT_GT(day.value, 0.0);
        minDay = std::min(minDay, day.value);
        maxDay = std::max(maxDay, day.value);
        EXPECT_TRUE(day.weekdayKnown);
    }
    EXPECT_GT(maxDay - minDay, 1.0);
    EXPECT_TRUE(result.scores.size() >= 4);
}

TEST(Forecast, WeekRejectsTooDistantStart) {
    const auto observations = syntheticHistory(3);
    const auto settings = testSettings();
    const auto lastDay = parking::dayStart(observations.back().capturedEpoch);
    parking::ForecastEngine engine(settings);
    const auto result = engine.forecastWeek(observations, "", parking::addDays(lastDay, 20));
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.status, "limited");
}
