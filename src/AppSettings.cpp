#include "parking/AppSettings.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <stdexcept>

namespace parking {
namespace {

std::string readString(const YAML::Node& node, const std::string& key, const std::string& fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        return node[key].as<std::string>();
    }
    return fallback;
}

double readDouble(const YAML::Node& node, const std::string& key, double fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        try {
            return node[key].as<double>();
        } catch (const YAML::Exception&) {
            return fallback;
        }
    }
    return fallback;
}

int readInt(const YAML::Node& node, const std::string& key, int fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        try {
            return node[key].as<int>();
        } catch (const YAML::Exception&) {
            return fallback;
        }
    }
    return fallback;
}

bool readBool(const YAML::Node& node, const std::string& key, bool fallback) {
    if (node && node[key] && node[key].IsScalar()) {
        try {
            return node[key].as<bool>();
        } catch (const YAML::Exception&) {
            return fallback;
        }
    }
    return fallback;
}

std::filesystem::path resolvePath(const std::filesystem::path& root, const std::string& value) {
    std::filesystem::path path = std::filesystem::u8path(value);
    if (path.is_absolute()) {
        return path.lexically_normal();
    }
    return (root / path).lexically_normal();
}

}  // namespace

AppSettings AppSettings::load(const std::filesystem::path& path) {
    AppSettings settings;
    settings.configPath = path;
    const std::filesystem::path parent = path.parent_path();
    settings.rootDir = parent.filename() == "config" ? parent.parent_path() : parent;
    if (settings.rootDir.empty()) {
        settings.rootDir = std::filesystem::current_path();
    }

    YAML::Node root;
    if (std::filesystem::exists(path)) {
        try {
            root = YAML::LoadFile(path.u8string());
        } catch (const YAML::Exception& error) {
            throw std::runtime_error("Cannot parse application config '" + path.u8string() +
                                     "': " + error.what());
        }
    }

    settings.databasePath = resolvePath(settings.rootDir, readString(root, "database", "data/parking.db"));
    settings.detectorConfigPath =
        resolvePath(settings.rootDir, readString(root, "detector_config", "config/settings.yaml"));

    const YAML::Node capacity = root["capacity"];
    settings.capacity.total = std::max(1.0, readDouble(capacity, "total", 112.0));
    const YAML::Node zones = capacity["zones"];
    if (zones && zones.IsMap()) {
        for (const auto& item : zones) {
            const std::string name = item.first.as<std::string>();
            const double value = item.second.as<double>();
            if (value > 0.0) {
                settings.capacity.zones[name] = value;
            }
        }
    }

    const YAML::Node quality = root["quality"];
    settings.quality.lowConfidence = std::clamp(readDouble(quality, "low_confidence", 0.5), 0.0, 1.0);
    settings.quality.lowConfidenceRatio = std::clamp(readDouble(quality, "low_confidence_ratio", 0.3), 0.0, 1.0);
    settings.quality.detectorNote =
        readString(quality, "detector_note",
                   "Счётчики получены детектором, а не эталонной разметкой: возможна "
                   "недооценка числа автомобилей, особенно ночью и на снегу.");

    const YAML::Node forecast = root["forecasting"];
    settings.forecast.binMinutes = std::max(1, readInt(forecast, "bin_minutes", 10));
    settings.forecast.seasonalPeriod = std::max(1, readInt(forecast, "seasonal_period", 144));
    settings.forecast.minHistoryBins = std::max(24, readInt(forecast, "min_history_bins", 216));
    settings.forecast.maxHorizonDays = std::max(1, readInt(forecast, "max_horizon_days", 14));
    settings.forecast.shortHorizonHours = std::max(1, readInt(forecast, "short_horizon_hours", 4));
    settings.forecast.backtestStepMinutes = std::max(10, readInt(forecast, "backtest_step_minutes", 60));
    settings.forecast.sarimaEnabled = readBool(forecast, "sarima_enabled", true);

    if (settings.capacity.zones.empty()) {
        settings.capacity.zones["zone_1"] = 94.0;
        settings.capacity.zones["zone_2"] = 18.0;
    }
    return settings;
}

}  // namespace parking
