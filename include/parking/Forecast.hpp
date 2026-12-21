#ifndef PARKING_FORECAST_HPP
#define PARKING_FORECAST_HPP

#include "parking/AppSettings.hpp"
#include "parking/Database.hpp"

#include <ctime>
#include <map>
#include <string>
#include <vector>

namespace parking {

struct ModelScore {
    std::string method;
    int horizonMinutes = 0;
    int samples = 0;
    double mae = 0.0;
    double rmse = 0.0;
    double mape = 0.0;
    double smape = 0.0;
};

struct ForecastPoint {
    std::time_t time = 0;
    double value = 0.0;
    double lower = 0.0;
    double upper = 0.0;
    double occupancyPercent = 0.0;
    std::map<std::string, double> zones;
    std::map<std::string, double> zoneOccupancyPercent;
};

struct DailyForecast {
    std::time_t dayStart = 0;
    double value = 0.0;          // mean count over the day
    double maxValue = 0.0;       // maximum hourly count
    double lower = 0.0;
    double upper = 0.0;
    double occupancyPercent = 0.0;
    double maxOccupancyPercent = 0.0;
    int busiestHour = 0;
    std::string reliability;
    bool weekdayKnown = true;
    std::map<std::string, double> zoneMean;
};

struct ForecastResult {
    bool ok = false;
    std::string status = "error";
    std::string message;
    std::string mode;         // point / daily
    std::string targetZone;   // empty = whole parking
    std::string method;
    std::string reliability;  // high / medium / low
    std::time_t origin = 0;
    std::time_t target = 0;
    double horizonHours = 0.0;
    int horizonBins = 0;
    double value = 0.0;
    double lower = 0.0;
    double upper = 0.0;
    double occupancyPercent = 0.0;
    std::map<std::string, double> zoneValues;
    std::map<std::string, double> zoneOccupancyPercent;
    std::vector<ForecastPoint> hourly;
    std::vector<DailyForecast> daily;
    std::vector<ModelScore> scores;
    std::vector<std::string> warnings;
    int historyBins = 0;
    int completeDays = 0;
    double historyDays = 0.0;
    double coveragePercent = 0.0;
};

class ForecastEngine {
public:
    explicit ForecastEngine(const AppSettings& settings);

    ForecastResult forecastPoint(const std::vector<FrameObservation>& observations,
                                 const std::string& zone, std::time_t target);
    ForecastResult forecastWeek(const std::vector<FrameObservation>& observations,
                                const std::string& zone, std::time_t startDate);

    static std::string methodLabel(const std::string& method);
    static std::string reliabilityLabel(const std::string& reliability);
    static std::string statusLabel(const std::string& status);

private:
    AppSettings settings_;
};

}  // namespace parking

#endif
