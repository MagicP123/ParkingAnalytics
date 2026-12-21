#ifndef PARKING_APP_SETTINGS_HPP
#define PARKING_APP_SETTINGS_HPP

#include <filesystem>
#include <map>
#include <string>

namespace parking {

struct CapacitySettings {
    double total = 112.0;
    std::map<std::string, double> zones;
};

struct QualitySettings {
    double lowConfidence = 0.5;
    double lowConfidenceRatio = 0.3;
    std::string detectorNote =
        "Счётчики получены детектором, а не эталонной разметкой. На проверочной "
        "выборке F1 около 0.88, recall около 0.81: возможна недооценка числа "
        "автомобилей, особенно ночью и на снегу.";
};

struct ForecastSettings {
    int binMinutes = 10;
    int seasonalPeriod = 144;
    int minHistoryBins = 216;
    int maxHorizonDays = 14;
    int shortHorizonHours = 4;
    int backtestStepMinutes = 60;
    bool sarimaEnabled = true;
};

struct AppSettings {
    std::filesystem::path rootDir;
    std::filesystem::path configPath;
    std::filesystem::path databasePath;
    std::filesystem::path detectorConfigPath;
    CapacitySettings capacity;
    QualitySettings quality;
    ForecastSettings forecast;

    static AppSettings load(const std::filesystem::path& path);
};

}  // namespace parking

#endif
