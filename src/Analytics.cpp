#include "parking/Analytics.hpp"

#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace parking {
namespace {

struct BinAccumulator {
    int frames = 0;
    double total = 0.0;
    std::map<std::string, double> zones;
};

std::string formatPercent(double value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << value;
    return out.str();
}

std::string formatGap(int minutes) {
    const int hours = minutes / 60;
    const int rest = minutes % 60;
    if (hours <= 0) {
        return std::to_string(rest) + " мин";
    }
    return std::to_string(hours) + " ч " + std::to_string(rest) + " мин";
}

bool hasFlag(const std::string& flags, const std::string& flag) {
    return (";" + flags + ";").find(";" + flag + ";") != std::string::npos;
}

}  // namespace

double Analytics::occupancyPercent(double count, double capacity) {
    if (capacity <= 0.0) {
        return 0.0;
    }
    return count / capacity * 100.0;
}

std::vector<Bin> Analytics::buildBins(const std::vector<FrameObservation>& observations,
                                      int binMinutes, const std::string& zone) {
    const int safeBin = std::max(1, binMinutes);
    std::map<std::time_t, BinAccumulator> groups;
    for (const auto& observation : observations) {
        const std::time_t bucket = floorToBin(observation.capturedEpoch, safeBin);
        auto& group = groups[bucket];
        ++group.frames;
        group.total += static_cast<double>(observation.total);
        for (const auto& [name, count] : observation.zoneCounts) {
            group.zones[name] += static_cast<double>(count);
        }
    }

    std::vector<Bin> result;
    result.reserve(groups.size());
    for (const auto& [start, group] : groups) {
        Bin bin;
        bin.start = start;
        bin.frames = group.frames;
        bin.total = group.total / static_cast<double>(std::max(1, group.frames));
        for (const auto& [name, sum] : group.zones) {
            bin.zones[name] = sum / static_cast<double>(std::max(1, group.frames));
        }
        if (zone.empty()) {
            bin.value = bin.total;
        } else {
            const auto found = bin.zones.find(zone);
            bin.value = found == bin.zones.end() ? 0.0 : found->second;
        }
        result.push_back(std::move(bin));
    }
    return result;
}

std::vector<Bin> Analytics::resampleBins(const std::vector<Bin>& bins, int bucketMinutes) {
    if (bucketMinutes <= 0 || bins.empty()) {
        return bins;
    }
    struct Accumulator {
        int bins = 0;
        int frames = 0;
        double total = 0.0;
        double value = 0.0;
        std::map<std::string, double> zones;
    };
    std::map<std::time_t, Accumulator> groups;
    for (const auto& bin : bins) {
        auto& group = groups[floorToBin(bin.start, bucketMinutes)];
        ++group.bins;
        group.frames += bin.frames;
        group.total += bin.total;
        group.value += bin.value;
        for (const auto& [name, value] : bin.zones) {
            group.zones[name] += value;
        }
    }
    std::vector<Bin> result;
    result.reserve(groups.size());
    for (const auto& [start, group] : groups) {
        const double divisor = static_cast<double>(std::max(1, group.bins));
        Bin bin;
        bin.start = start;
        bin.frames = group.frames;
        bin.total = group.total / divisor;
        bin.value = group.value / divisor;
        for (const auto& [name, value] : group.zones) {
            bin.zones[name] = value / divisor;
        }
        result.push_back(std::move(bin));
    }
    return result;
}

std::vector<Bin> Analytics::filterBins(const std::vector<Bin>& bins, std::time_t from,
                                       std::time_t to) {
    std::vector<Bin> result;
    for (const auto& bin : bins) {
        if (from > 0 && bin.start < from) {
            continue;
        }
        if (to > 0 && bin.start > to) {
            continue;
        }
        result.push_back(bin);
    }
    return result;
}

std::vector<HourPoint> Analytics::byHour(const std::vector<Bin>& bins) {
    struct Acc {
        double sum = 0.0;
        int count = 0;
    };
    std::map<int, Acc> groups;
    for (const auto& bin : bins) {
        const int hour = hourOfDay(bin.start);
        groups[hour].sum += bin.value;
        ++groups[hour].count;
    }
    std::vector<HourPoint> result;
    for (const auto& [hour, acc] : groups) {
        HourPoint point;
        point.hour = hour;
        point.bins = acc.count;
        point.mean = acc.count > 0 ? acc.sum / static_cast<double>(acc.count) : 0.0;
        result.push_back(point);
    }
    return result;
}

std::vector<WeekdayPoint> Analytics::byWeekday(const std::vector<Bin>& bins) {
    struct Acc {
        double sum = 0.0;
        double minimum = 0.0;
        double maximum = 0.0;
        int count = 0;
        bool initialized = false;
    };
    std::map<int, Acc> groups;
    for (const auto& bin : bins) {
        auto& acc = groups[dayOfWeek(bin.start)];
        if (!acc.initialized) {
            acc.minimum = bin.value;
            acc.maximum = bin.value;
            acc.initialized = true;
        }
        acc.sum += bin.value;
        acc.minimum = std::min(acc.minimum, bin.value);
        acc.maximum = std::max(acc.maximum, bin.value);
        ++acc.count;
    }
    std::vector<WeekdayPoint> result;
    for (const auto& [day, acc] : groups) {
        WeekdayPoint point;
        point.dayOfWeek = day;
        point.bins = acc.count;
        point.mean = acc.count > 0 ? acc.sum / static_cast<double>(acc.count) : 0.0;
        point.minimum = acc.minimum;
        point.maximum = acc.maximum;
        result.push_back(point);
    }
    return result;
}

SummaryStats Analytics::summarize(const std::vector<Bin>& bins, double capacity) {
    SummaryStats summary;
    if (bins.empty()) {
        return summary;
    }
    summary.bins = static_cast<int>(bins.size());
    summary.first = bins.front().start;
    summary.last = bins.back().start;
    summary.minimum = bins.front().value;
    summary.maximum = bins.front().value;
    double sum = 0.0;
    for (const auto& bin : bins) {
        sum += bin.value;
        summary.frames += bin.frames;
        summary.minimum = std::min(summary.minimum, bin.value);
        summary.maximum = std::max(summary.maximum, bin.value);
    }
    summary.mean = sum / static_cast<double>(bins.size());
    summary.occupancyPercent = occupancyPercent(summary.mean, capacity);

    const auto hours = byHour(bins);
    for (const auto& hour : hours) {
        if (summary.busiestHour < 0 || hour.mean > summary.busiestHourMean) {
            summary.busiestHour = hour.hour;
            summary.busiestHourMean = hour.mean;
        }
    }
    const auto weekdays = byWeekday(bins);
    for (const auto& day : weekdays) {
        if (summary.busiestWeekday < 0 || day.mean > summary.busiestWeekdayMean) {
            summary.busiestWeekday = day.dayOfWeek;
            summary.busiestWeekdayMean = day.mean;
        }
    }
    return summary;
}

std::vector<ZoneSeriesStats> Analytics::zoneStats(const std::vector<FrameObservation>& observations,
                                                  const AppSettings& settings, int binMinutes) {
    std::set<std::string> names;
    for (const auto& observation : observations) {
        for (const auto& [name, count] : observation.zoneCounts) {
            (void)count;
            names.insert(name);
        }
    }
    const auto totalBins = buildBins(observations, binMinutes);
    double totalMean = 0.0;
    if (!totalBins.empty()) {
        double sum = 0.0;
        for (const auto& bin : totalBins) {
            sum += bin.total;
        }
        totalMean = sum / static_cast<double>(totalBins.size());
    }

    std::vector<ZoneSeriesStats> result;
    for (const auto& name : names) {
        const auto bins = buildBins(observations, binMinutes, name);
        if (bins.empty()) {
            continue;
        }
        ZoneSeriesStats stats;
        stats.name = name;
        stats.bins = static_cast<int>(bins.size());
        double sum = 0.0;
        stats.maximum = bins.front().value;
        for (const auto& bin : bins) {
            sum += bin.value;
            stats.maximum = std::max(stats.maximum, bin.value);
        }
        stats.mean = sum / static_cast<double>(bins.size());
        const auto capacityIt = settings.capacity.zones.find(name);
        if (capacityIt != settings.capacity.zones.end()) {
            stats.capacity = capacityIt->second;
            stats.occupancyPercent = occupancyPercent(stats.mean, stats.capacity);
        }
        if (totalMean > 0.0) {
            stats.sharePercent = stats.mean / totalMean * 100.0;
        }
        result.push_back(std::move(stats));
    }
    std::sort(result.begin(), result.end(), [](const ZoneSeriesStats& a, const ZoneSeriesStats& b) {
        if (std::abs(a.mean - b.mean) > 1e-9) {
            return a.mean > b.mean;
        }
        return a.name < b.name;
    });
    return result;
}

PeriodComparison Analytics::comparePeriods(const std::vector<FrameObservation>& observations,
                                           std::time_t firstFrom, std::time_t firstTo,
                                           std::time_t secondFrom, std::time_t secondTo,
                                           const AppSettings& settings, const std::string& zone) {
    PeriodComparison comparison;
    comparison.first.from = firstFrom;
    comparison.first.to = firstTo;
    comparison.second.from = secondFrom;
    comparison.second.to = secondTo;

    auto select = [&](std::time_t from, std::time_t to) {
        std::vector<FrameObservation> selected;
        for (const auto& observation : observations) {
            if (from > 0 && observation.capturedEpoch < from) {
                continue;
            }
            if (to > 0 && observation.capturedEpoch > to) {
                continue;
            }
            selected.push_back(observation);
        }
        return selected;
    };

    const double capacity = zone.empty() ? settings.capacity.total : [&]() {
        const auto found = settings.capacity.zones.find(zone);
        return found == settings.capacity.zones.end() ? 0.0 : found->second;
    }();

    comparison.first.summary =
        summarize(buildBins(select(firstFrom, firstTo), settings.forecast.binMinutes, zone), capacity);
    comparison.second.summary =
        summarize(buildBins(select(secondFrom, secondTo), settings.forecast.binMinutes, zone), capacity);
    comparison.meanDelta = comparison.second.summary.mean - comparison.first.summary.mean;
    if (comparison.first.summary.mean > 1e-9) {
        comparison.percentDelta = comparison.meanDelta / comparison.first.summary.mean * 100.0;
    }
    return comparison;
}

QualityReport Analytics::assessQuality(const std::vector<FrameObservation>& observations,
                                       const AppSettings& settings, int detectorVersionCount) {
    QualityReport report;
    report.totalFrames = static_cast<int>(observations.size());
    if (observations.empty()) {
        report.issues.push_back({"empty", "Нет данных",
                                 "В активной версии детектора ещё нет наблюдений. "
                                 "Обработайте фотографии или импортируйте occupancy.csv.",
                                 "critical"});
        return report;
    }

    std::vector<FrameObservation> sorted = observations;
    std::sort(sorted.begin(), sorted.end(), [](const FrameObservation& a, const FrameObservation& b) {
        return a.capturedEpoch < b.capturedEpoch;
    });
    report.first = sorted.front().capturedEpoch;
    report.last = sorted.back().capturedEpoch;
    report.historyDays =
        static_cast<double>(report.last - report.first) / 86400.0;

    const int binMinutes = std::max(1, settings.forecast.binMinutes);
    const std::time_t binSeconds = static_cast<std::time_t>(binMinutes) * 60;
    std::set<std::time_t> uniqueBins;
    std::map<std::time_t, int> binsPerDay;
    for (const auto& observation : sorted) {
        const std::time_t bin = floorToBin(observation.capturedEpoch, binMinutes);
        uniqueBins.insert(bin);
        ++binsPerDay[dayStart(observation.capturedEpoch)];
        if (hasFlag(observation.qualityFlags, "low_confidence") ||
            hasFlag(observation.qualityFlags, "many_low_confidence")) {
            ++report.lowConfidenceFrames;
        }
        if (hasFlag(observation.qualityFlags, "imported_csv")) {
            ++report.importedFrames;
        }
        if (hasFlag(observation.qualityFlags, "zero_daytime")) {
            ++report.zeroDaytimeFrames;
        }
        const int dow = dayOfWeek(observation.capturedEpoch);
        if (dow == 0 || dow == 6) {
            ++report.weekendFrames;
        }
    }
    report.actualBins = static_cast<int>(uniqueBins.size());
    const std::time_t firstBin = floorToBin(report.first, binMinutes);
    const std::time_t lastBin = floorToBin(report.last, binMinutes);
    report.expectedBins =
        static_cast<int>((lastBin - firstBin) / binSeconds) + 1;
    if (report.expectedBins > 0) {
        report.coveragePercent = static_cast<double>(report.actualBins) /
                                 static_cast<double>(report.expectedBins) * 100.0;
    }

    std::time_t previous = 0;
    for (const std::time_t bin : uniqueBins) {
        if (previous != 0) {
            const std::time_t delta = bin - previous;
            if (delta > binSeconds * 1.5) {
                ++report.gaps;
                report.largestGapMinutes =
                    std::max(report.largestGapMinutes, static_cast<int>(delta / 60));
            }
        }
        previous = bin;
    }
    report.uniqueDays = static_cast<int>(binsPerDay.size());
    const std::time_t firstDay = dayStart(report.first);
    const std::time_t lastDay = dayStart(report.last);
    const int fullDayBins = std::max(1, (24 * 60) / binMinutes);
    const int completeThreshold = static_cast<int>(fullDayBins * 0.8);
    for (std::time_t day = firstDay; day <= lastDay; day = addDays(day, 1)) {
        const auto found = binsPerDay.find(day);
        const int count = found == binsPerDay.end() ? 0 : found->second;
        if (count >= completeThreshold) {
            ++report.completeDays;
        } else if (day != firstDay && day != lastDay) {
            ++report.incompleteDays;
        }
    }

    if (report.coveragePercent < 85.0) {
        report.issues.push_back({"coverage", "Покрытие истории",
                                 "Заполнено " + formatPercent(report.coveragePercent) + "% бинов (" +
                                     std::to_string(report.actualBins) + " из " +
                                     std::to_string(report.expectedBins) +
                                     "). Пропуски не интерполируются.",
                                 "warning"});
    }
    if (report.gaps > 0) {
        report.issues.push_back({"gaps", "Разрывы в наблюдениях",
                                 "Обнаружено разрывов: " + std::to_string(report.gaps) +
                                     ", максимальный — " + formatGap(report.largestGapMinutes) +
                                     ". Через разрыв прогноз не строится.",
                                 "warning"});
    }
    if (report.incompleteDays > 0) {
        report.issues.push_back({"incomplete_days", "Неполные дни",
                                 "Неполных дней внутри периода: " +
                                     std::to_string(report.incompleteDays) +
                                     ". Они исключаются из суточных профилей.",
                                 "warning"});
    }
    if (report.weekendFrames == 0) {
        report.issues.push_back({"weekends", "Нет данных за выходные",
                                 "В истории нет суббот и воскресений. Прогноз на выходные "
                                 "будет опираться на будний профиль с пониженной надёжностью.",
                                 "warning"});
    }
    if (report.historyDays < 3.0) {
        report.issues.push_back({"short_history", "Короткая история",
                                 "История короче 3 суток (" +
                                     formatPercent(report.historyDays * 24.0) +
                                     " ч). Недельные закономерности не оцениваются.",
                                 "warning"});
    }
    const double lowShare = report.totalFrames > 0
                                ? static_cast<double>(report.lowConfidenceFrames) /
                                      static_cast<double>(report.totalFrames) * 100.0
                                : 0.0;
    if (report.lowConfidenceFrames > 0 && lowShare >= 5.0) {
        report.issues.push_back({"low_confidence", "Низкая уверенность детектора",
                                 "На " + std::to_string(report.lowConfidenceFrames) + " кадрах (" +
                                     formatPercent(lowShare) +
                                     "%) средняя уверенность низкая или много слабых детекций. "
                                     "Счётчики могут быть завышены.",
                                 "warning"});
    }
    if (report.zeroDaytimeFrames > 0) {
        report.issues.push_back({"zero_daytime", "Нулевые дневные кадры",
                                 "Кадров с нулём автомобилей в светлое время: " +
                                     std::to_string(report.zeroDaytimeFrames) +
                                     ". Возможна аномалия камеры или закрытие парковки.",
                                 "info"});
    }
    if (report.importedFrames > 0) {
        report.issues.push_back({"imported", "Импортированная история",
                                 "Импортировано кадров: " + std::to_string(report.importedFrames) +
                                     ". Качество оценено по доступным данным детектора.",
                                 "info"});
    }
    if (detectorVersionCount > 1) {
        report.issues.push_back({"versions", "Несколько версий детектора",
                                 "В базе " + std::to_string(detectorVersionCount) +
                                     " версий детектора. Статистика считается по активной версии; "
                                     "сравнение доступно на вкладке обработки.",
                                 "info"});
    }
    if (report.issues.empty()) {
        report.issues.push_back({"ok", "Данные в порядке",
                                 "Существенных пропусков и проблем качества не обнаружено.",
                                 "info"});
    }
    return report;
}

std::vector<std::string> Analytics::splitFlags(const std::string& flags) {
    std::vector<std::string> result;
    std::string current;
    std::istringstream input(flags);
    while (std::getline(input, current, ';')) {
        if (!current.empty()) {
            result.push_back(current);
        }
    }
    return result;
}

std::string Analytics::flagLabel(const std::string& flag) {
    if (flag == "imported_csv") return "импорт CSV";
    if (flag == "confidence_unknown") return "уверенность неизвестна";
    if (flag == "low_confidence") return "низкая уверенность";
    if (flag == "many_low_confidence") return "много слабых детекций";
    if (flag == "zero_daytime") return "ноль днём";
    return flag;
}

}  // namespace parking
