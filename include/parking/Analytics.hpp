#ifndef PARKING_ANALYTICS_HPP
#define PARKING_ANALYTICS_HPP

#include "parking/AppSettings.hpp"
#include "parking/Database.hpp"

#include <ctime>
#include <map>
#include <string>
#include <vector>

namespace parking {

struct Bin {
    std::time_t start = 0;
    int frames = 0;
    double total = 0.0;
    std::map<std::string, double> zones;
    double value = 0.0;  // total or selected zone
};

struct HourPoint {
    int hour = 0;
    double mean = 0.0;
    int bins = 0;
};

struct WeekdayPoint {
    int dayOfWeek = 0;
    double mean = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
    int bins = 0;
};

struct SummaryStats {
    int bins = 0;
    int frames = 0;
    double mean = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
    double occupancyPercent = 0.0;
    std::time_t first = 0;
    std::time_t last = 0;
    int busiestHour = -1;
    double busiestHourMean = 0.0;
    int busiestWeekday = -1;
    double busiestWeekdayMean = 0.0;
};

struct ZoneSeriesStats {
    std::string name;
    int bins = 0;
    double mean = 0.0;
    double maximum = 0.0;
    double capacity = 0.0;
    double occupancyPercent = 0.0;
    double sharePercent = 0.0;
};

struct PeriodStats {
    std::time_t from = 0;
    std::time_t to = 0;
    SummaryStats summary;
};

struct PeriodComparison {
    PeriodStats first;
    PeriodStats second;
    double meanDelta = 0.0;
    double percentDelta = 0.0;
};

struct QualityIssue {
    std::string code;
    std::string title;
    std::string detail;
    std::string severity;  // info, warning, critical
};

struct QualityReport {
    int totalFrames = 0;
    int expectedBins = 0;
    int actualBins = 0;
    double coveragePercent = 0.0;
    int gaps = 0;
    int largestGapMinutes = 0;
    int incompleteDays = 0;
    int completeDays = 0;
    int uniqueDays = 0;
    int weekendFrames = 0;
    int lowConfidenceFrames = 0;
    int importedFrames = 0;
    int zeroDaytimeFrames = 0;
    double historyDays = 0.0;
    std::time_t first = 0;
    std::time_t last = 0;
    std::vector<QualityIssue> issues;
};

class Analytics {
public:
    static std::vector<Bin> buildBins(const std::vector<FrameObservation>& observations,
                                      int binMinutes = 10, const std::string& zone = {});
    static std::vector<Bin> resampleBins(const std::vector<Bin>& bins, int bucketMinutes);
    static std::vector<Bin> filterBins(const std::vector<Bin>& bins, std::time_t from,
                                       std::time_t to);
    static SummaryStats summarize(const std::vector<Bin>& bins, double capacity);
    static std::vector<HourPoint> byHour(const std::vector<Bin>& bins);
    static std::vector<WeekdayPoint> byWeekday(const std::vector<Bin>& bins);
    static std::vector<ZoneSeriesStats> zoneStats(const std::vector<FrameObservation>& observations,
                                                  const AppSettings& settings,
                                                  int binMinutes = 10);
    static PeriodComparison comparePeriods(const std::vector<FrameObservation>& observations,
                                           std::time_t firstFrom, std::time_t firstTo,
                                           std::time_t secondFrom, std::time_t secondTo,
                                           const AppSettings& settings,
                                           const std::string& zone = {});
    static QualityReport assessQuality(const std::vector<FrameObservation>& observations,
                                       const AppSettings& settings, int detectorVersionCount);
    static double occupancyPercent(double count, double capacity);
    static std::vector<std::string> splitFlags(const std::string& flags);
    static std::string flagLabel(const std::string& flag);
};

}  // namespace parking

#endif
