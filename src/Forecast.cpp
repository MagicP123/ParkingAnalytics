#include "parking/Forecast.hpp"

#include "parking/Analytics.hpp"
#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace parking {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct Point {
    std::time_t time = 0;
    double value = 0.0;
};

struct Series {
    std::vector<Point> points;
};

struct ModelScoreAccumulator {
    std::vector<double> absErrors;
    std::vector<double> sqErrors;
    double mapeSum = 0.0;
    int mapeCount = 0;
    double smapeSum = 0.0;
    int smapeCount = 0;

    void add(double actual, double predicted) {
        const double error = predicted - actual;
        absErrors.push_back(std::abs(error));
        sqErrors.push_back(error * error);
        if (std::abs(actual) > 1e-9) {
            mapeSum += std::abs(error) / std::abs(actual);
            ++mapeCount;
        }
        const double denominator = std::abs(actual) + std::abs(predicted);
        if (denominator > 1e-9) {
            smapeSum += 2.0 * std::abs(error) / denominator;
            ++smapeCount;
        }
    }

    void fill(ModelScore& score) const {
        score.samples = static_cast<int>(absErrors.size());
        if (score.samples == 0) {
            return;
        }
        double absSum = 0.0;
        double sqSum = 0.0;
        for (const double value : absErrors) {
            absSum += value;
        }
        for (const double value : sqErrors) {
            sqSum += value;
        }
        score.mae = absSum / static_cast<double>(score.samples);
        score.rmse = std::sqrt(sqSum / static_cast<double>(score.samples));
        score.mape = mapeCount > 0 ? mapeSum / static_cast<double>(mapeCount) * 100.0 : 0.0;
        score.smape = smapeCount > 0 ? smapeSum / static_cast<double>(smapeCount) * 100.0 : 0.0;
    }
};

Series extractSeries(const std::vector<FrameObservation>& observations, const std::string& zone,
                     int binMinutes) {
    Series series;
    const auto bins = Analytics::buildBins(observations, binMinutes, zone);
    series.points.reserve(bins.size());
    for (const auto& bin : bins) {
        series.points.push_back({bin.start, bin.value});
    }
    return series;
}

std::vector<Point> tailSegment(const std::vector<Point>& points, int binMinutes) {
    if (points.empty()) {
        return {};
    }
    const std::time_t binSeconds = static_cast<std::time_t>(std::max(1, binMinutes)) * 60;
    std::size_t start = 0;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const std::time_t delta = points[i].time - points[i - 1].time;
        if (delta > binSeconds * 3 / 2) {
            start = i;
        }
    }
    return std::vector<Point>(points.begin() + static_cast<std::ptrdiff_t>(start), points.end());
}

double meanValues(const std::vector<Point>& points) {
    if (points.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (const auto& point : points) {
        sum += point.value;
    }
    return sum / static_cast<double>(points.size());
}

double meanValue(const Series& series) {
    return meanValues(series.points);
}

// ---------------------------------------------------------------------------
// SARIMA(1,0,1)(0,1,0)_period: ARMA(1,1) on seasonal differences.
// ---------------------------------------------------------------------------

struct ArmaFit {
    bool valid = false;
    double c = 0.0;
    double phi = 0.0;
    double theta = 0.0;
    double sse = 0.0;
    std::vector<double> z;
    std::vector<double> residuals;
    int period = 144;
};

double armaSse(const std::vector<double>& z, double phi, double theta, double meanZ) {
    if (z.size() < 5) {
        return std::numeric_limits<double>::infinity();
    }
    const double c = meanZ * (1.0 - phi);
    double ePrev = 0.0;
    double sum = 0.0;
    for (std::size_t t = 1; t < z.size(); ++t) {
        const double predicted = c + phi * z[t - 1] + theta * ePrev;
        const double e = z[t] - predicted;
        sum += e * e;
        if (!std::isfinite(sum)) {
            return std::numeric_limits<double>::infinity();
        }
        ePrev = e;
    }
    return sum;
}

ArmaFit fitArma(const std::vector<Point>& segment, int period) {
    ArmaFit fit;
    fit.period = period;
    if (segment.size() <= static_cast<std::size_t>(period) + 12) {
        return fit;
    }
    const std::size_t n = segment.size();
    fit.z.resize(n - static_cast<std::size_t>(period));
    for (std::size_t i = 0; i < fit.z.size(); ++i) {
        fit.z[i] = segment[i + static_cast<std::size_t>(period)].value - segment[i].value;
    }
    double meanZ = 0.0;
    for (const double value : fit.z) {
        meanZ += value;
    }
    meanZ /= static_cast<double>(fit.z.size());
    double scale = 1.0;
    for (const double value : fit.z) {
        scale = std::max(scale, std::abs(value));
    }
    if (scale < 1e-9) {
        return fit;
    }

    double bestPhi = 0.0;
    double bestTheta = 0.0;
    double bestSse = std::numeric_limits<double>::infinity();
    for (int ip = -6; ip <= 6; ++ip) {
        const double phi = static_cast<double>(ip) * 0.15;
        for (int it = -6; it <= 6; ++it) {
            const double theta = static_cast<double>(it) * 0.15;
            const double sse = armaSse(fit.z, phi, theta, meanZ);
            if (sse < bestSse) {
                bestSse = sse;
                bestPhi = phi;
                bestTheta = theta;
            }
        }
    }
    // Local refinement around the coarse optimum.
    double step = 0.05;
    for (int iteration = 0; iteration < 3; ++iteration) {
        const double centerPhi = bestPhi;
        const double centerTheta = bestTheta;
        for (int ip = -2; ip <= 2; ++ip) {
            for (int it = -2; it <= 2; ++it) {
                const double phi = std::clamp(centerPhi + static_cast<double>(ip) * step, -0.95, 0.95);
                const double theta = std::clamp(centerTheta + static_cast<double>(it) * step, -0.95, 0.95);
                const double sse = armaSse(fit.z, phi, theta, meanZ);
                if (sse < bestSse) {
                    bestSse = sse;
                    bestPhi = phi;
                    bestTheta = theta;
                }
            }
        }
        step *= 0.4;
    }
    if (!std::isfinite(bestSse)) {
        return fit;
    }

    fit.valid = true;
    fit.phi = bestPhi;
    fit.theta = bestTheta;
    fit.c = meanZ * (1.0 - fit.phi);
    fit.sse = bestSse;
    fit.residuals.assign(fit.z.size(), 0.0);
    double ePrev = 0.0;
    for (std::size_t t = 1; t < fit.z.size(); ++t) {
        const double e = fit.z[t] - (fit.c + fit.phi * fit.z[t - 1] + fit.theta * ePrev);
        fit.residuals[t] = e;
        ePrev = e;
    }
    return fit;
}

std::vector<double> sarimaForecast(const std::vector<Point>& segment, const ArmaFit& fit,
                                   int steps) {
    std::vector<double> result;
    if (!fit.valid || steps <= 0) {
        return result;
    }
    const int n = static_cast<int>(segment.size());
    const int period = fit.period;
    std::vector<double> zForecast(static_cast<std::size_t>(steps) + 1, 0.0);
    zForecast[0] = fit.z.back();
    const double lastResidual = fit.residuals.empty() ? 0.0 : fit.residuals.back();
    for (int k = 1; k <= steps; ++k) {
        zForecast[static_cast<std::size_t>(k)] =
            fit.c + fit.phi * zForecast[static_cast<std::size_t>(k - 1)] +
            (k == 1 ? fit.theta * lastResidual : 0.0);
    }
    std::vector<double> extended;
    extended.reserve(static_cast<std::size_t>(steps));
    for (int k = 1; k <= steps; ++k) {
        const int targetIndex = n - 1 + k;
        const int referenceIndex = targetIndex - period;
        double base = 0.0;
        if (referenceIndex < 0) {
            base = segment.front().value;
        } else if (referenceIndex < n) {
            base = segment[static_cast<std::size_t>(referenceIndex)].value;
        } else {
            const std::size_t forecastIndex = static_cast<std::size_t>(referenceIndex - n);
            base = forecastIndex < extended.size() ? extended[forecastIndex] : extended.back();
        }
        const double value = std::max(0.0, base + zForecast[static_cast<std::size_t>(k)]);
        extended.push_back(value);
    }
    result = extended;
    return result;
}

// ---------------------------------------------------------------------------
// SES
// ---------------------------------------------------------------------------

struct SesFit {
    double alpha = 0.5;
    double level = 0.0;
    bool valid = false;
};

SesFit fitSes(const std::vector<Point>& points) {
    SesFit best;
    if (points.empty()) {
        return best;
    }
    double bestSse = std::numeric_limits<double>::infinity();
    for (int step = 1; step <= 49; ++step) {
        const double alpha = 0.02 * static_cast<double>(step);
        double level = points.front().value;
        double sse = 0.0;
        for (std::size_t i = 1; i < points.size(); ++i) {
            const double error = points[i].value - level;
            sse += error * error;
            level += alpha * error;
        }
        if (sse < bestSse) {
            bestSse = sse;
            best.alpha = alpha;
            best.level = level;
            best.valid = true;
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Seasonal profile: time-of-day x weekday factor x recent level.
// ---------------------------------------------------------------------------

struct ProfileModel {
    int binMinutes = 10;
    int period = 144;
    double overall = 0.0;
    std::vector<double> slotMean;
    std::vector<int> slotCount;
    std::array<double, 7> weekdayFactor{};
    std::array<int, 7> weekdayDays{};
    double levelAdjust = 1.0;
    bool valid = false;

    int slotOf(std::time_t time) const {
        const int minutes = minuteOfDay(time);
        int slot = minutes / std::max(1, binMinutes);
        if (slot < 0) {
            slot = 0;
        }
        if (slot >= period) {
            slot = period - 1;
        }
        return slot;
    }

    double slotValue(int slot) const {
        if (slot >= 0 && slot < static_cast<int>(slotMean.size()) && slotCount[static_cast<std::size_t>(slot)] > 0) {
            return slotMean[static_cast<std::size_t>(slot)];
        }
        // Fallback: average of observed slots within the same hour.
        if (binMinutes > 0 && 60 % binMinutes == 0) {
            const int perHour = std::max(1, 60 / binMinutes);
            const int hour = slot / perHour;
            double sum = 0.0;
            int count = 0;
            for (int i = hour * perHour; i < std::min(period, (hour + 1) * perHour); ++i) {
                if (slotCount[static_cast<std::size_t>(i)] > 0) {
                    sum += slotMean[static_cast<std::size_t>(i)];
                    ++count;
                }
            }
            if (count > 0) {
                return sum / static_cast<double>(count);
            }
        }
        return overall;
    }

    double predict(std::time_t time) const {
        if (!valid) {
            return 0.0;
        }
        const double base = slotValue(slotOf(time));
        const double factor = weekdayFactor[static_cast<std::size_t>(dayOfWeek(time))];
        return std::max(0.0, base * factor * levelAdjust);
    }
};

ProfileModel fitProfile(const std::vector<Point>& history, const std::vector<Point>& recent,
                        int binMinutes, int period) {
    ProfileModel model;
    model.binMinutes = std::max(1, binMinutes);
    model.period = std::max(1, period);
    model.slotMean.assign(static_cast<std::size_t>(model.period), 0.0);
    model.slotCount.assign(static_cast<std::size_t>(model.period), 0);
    model.weekdayFactor.fill(1.0);
    model.weekdayDays.fill(0);
    if (history.empty()) {
        return model;
    }

    double sumAll = 0.0;
    for (const auto& point : history) {
        const int slot = model.slotOf(point.time);
        model.slotMean[static_cast<std::size_t>(slot)] += point.value;
        model.slotCount[static_cast<std::size_t>(slot)] += 1;
        sumAll += point.value;
    }
    model.overall = sumAll / static_cast<double>(history.size());
    for (int i = 0; i < model.period; ++i) {
        if (model.slotCount[static_cast<std::size_t>(i)] > 0) {
            model.slotMean[static_cast<std::size_t>(i)] /=
                static_cast<double>(model.slotCount[static_cast<std::size_t>(i)]);
        }
    }

    // Count distinct days meeting the completeness threshold per weekday.
    std::map<std::time_t, int> binsPerDay;
    for (const auto& point : history) {
        ++binsPerDay[dayStart(point.time)];
    }
    const int completeThreshold = std::max(1, model.period * 8 / 10);
    std::array<std::set<std::time_t>, 7> weekdayDaySets;
    for (const auto& [day, count] : binsPerDay) {
        if (count >= completeThreshold) {
            weekdayDaySets[static_cast<std::size_t>(dayOfWeek(day))].insert(day);
        }
    }
    for (int d = 0; d < 7; ++d) {
        model.weekdayDays[static_cast<std::size_t>(d)] =
            static_cast<int>(weekdayDaySets[static_cast<std::size_t>(d)].size());
    }

    // Raw weekday ratios using observed slots only.
    std::array<double, 7> sumY{};
    std::array<double, 7> sumBase{};
    std::array<int, 7> count{};
    for (const auto& point : history) {
        const int slot = model.slotOf(point.time);
        if (model.slotCount[static_cast<std::size_t>(slot)] <= 0) {
            continue;
        }
        const int dow = dayOfWeek(point.time);
        sumY[static_cast<std::size_t>(dow)] += point.value;
        sumBase[static_cast<std::size_t>(dow)] += model.slotMean[static_cast<std::size_t>(slot)];
        ++count[static_cast<std::size_t>(dow)];
    }
    for (int d = 0; d < 7; ++d) {
        if (model.weekdayDays[static_cast<std::size_t>(d)] >= 2 &&
            sumBase[static_cast<std::size_t>(d)] > 1e-6 &&
            count[static_cast<std::size_t>(d)] > 0) {
            const double ratio = sumY[static_cast<std::size_t>(d)] / sumBase[static_cast<std::size_t>(d)];
            model.weekdayFactor[static_cast<std::size_t>(d)] = std::clamp(ratio, 0.55, 1.6);
        }
    }

    // Recent level correction based on the latest continuous segment.
    if (!recent.empty()) {
        const std::size_t take = std::min<std::size_t>(recent.size(), static_cast<std::size_t>(model.period));
        const std::vector<Point> window(recent.end() - static_cast<std::ptrdiff_t>(take), recent.end());
        double actualSum = 0.0;
        double expectedSum = 0.0;
        for (const auto& point : window) {
            actualSum += point.value;
            const int slot = model.slotOf(point.time);
            expectedSum += model.slotValue(slot) *
                           model.weekdayFactor[static_cast<std::size_t>(dayOfWeek(point.time))];
        }
        if (expectedSum > 1e-6 && actualSum > 0.0) {
            const double ratio = actualSum / expectedSum;
            model.levelAdjust = std::clamp(ratio, 0.6, 1.5);
        } else if (actualSum <= 1e-6) {
            model.levelAdjust = 0.5;
        }
    }
    model.valid = true;
    return model;
}

double profileForecastAt(const ProfileModel& model, std::time_t target) {
    return model.predict(target);
}

// ---------------------------------------------------------------------------
// Backtesting
// ---------------------------------------------------------------------------

struct BacktestResult {
    std::vector<ModelScore> scores;
    double profileDailyMae = -1.0;
    int profileDailyDays = 0;
};

ModelScore& findScore(std::vector<ModelScore>& scores, const std::string& method, int horizon) {
    for (auto& score : scores) {
        if (score.method == method && score.horizonMinutes == horizon) {
            return score;
        }
    }
    scores.push_back(ModelScore{method, horizon, 0, 0.0, 0.0, 0.0, 0.0});
    return scores.back();
}

BacktestResult runBacktest(const Series& series, const std::vector<Point>& tail, int binMinutes,
                           int period, bool sarimaEnabled, int backtestStepMinutes,
                           bool includeProfileDaily) {
    BacktestResult result;
    const std::time_t binSeconds = static_cast<std::time_t>(std::max(1, binMinutes)) * 60;
    const std::vector<int> horizonBins = {std::max(1, 30 / std::max(1, binMinutes)),
                                          std::max(1, 60 / std::max(1, binMinutes)),
                                          std::max(1, 240 / std::max(1, binMinutes))};
    const int maxHorizon = horizonBins.back();
    const std::vector<std::string> methods = {"persistence", "ma", "ses", "seasonal_naive",
                                              "sarima", "profile"};

    if (series.points.size() > 20 && tail.size() > 20) {
        // Index points in the series by time for leak-free seasonal lookups.
        std::unordered_map<std::time_t, std::size_t> indexByTime;
        for (std::size_t i = 0; i < series.points.size(); ++i) {
            indexByTime[series.points[i].time] = i;
        }

        // Work on the latest continuous segment; origin indices are relative to it.
        const std::size_t offset = series.points.size() - tail.size();
        const int n = static_cast<int>(tail.size());
        const int seed = std::min(n - maxHorizon - 1,
                                  std::max(period + 6, static_cast<int>(tail.size() / 2)));
        const int step = std::max(1, backtestStepMinutes / std::max(1, binMinutes));

        std::map<std::pair<std::string, int>, ModelScoreAccumulator> accumulators;
        if (seed >= period + 4) {
            for (int origin = seed; origin + maxHorizon < n; origin += step) {
                const int globalOrigin = static_cast<int>(offset) + origin;
                std::vector<Point> training(series.points.begin(),
                                            series.points.begin() + globalOrigin + 1);
                std::vector<Point> tailTraining(tail.begin(), tail.begin() + origin + 1);

                const ArmaFit arma = sarimaEnabled ? fitArma(tailTraining, period) : ArmaFit{};
                std::vector<double> sarimaPath;
                if (arma.valid) {
                    sarimaPath = sarimaForecast(tailTraining, arma, maxHorizon);
                }
                const SesFit ses = fitSes(tailTraining);
                const ProfileModel profile = fitProfile(training, tailTraining, binMinutes, period);

                const double persistence = tail[static_cast<std::size_t>(origin)].value;
                const int window = std::min(6, origin + 1);
                double maSum = 0.0;
                for (int i = origin - window + 1; i <= origin; ++i) {
                    maSum += tail[static_cast<std::size_t>(i)].value;
                }
                const double ma = maSum / static_cast<double>(window);

                for (const int h : horizonBins) {
                    const int targetIndex = origin + h;
                    const std::time_t targetTime = tail[static_cast<std::size_t>(origin)].time +
                                                   static_cast<std::time_t>(h) * binSeconds;
                    const double actual = tail[static_cast<std::size_t>(targetIndex)].value;
                    const int horizonMinutes = h * binMinutes;
                    auto addPrediction = [&](const std::string& method, double predicted) {
                        if (!std::isfinite(predicted)) {
                            return;
                        }
                        accumulators[{method, horizonMinutes}].add(actual, std::max(0.0, predicted));
                    };
                    addPrediction("persistence", persistence);
                    addPrediction("ma", ma);
                    if (ses.valid) {
                        addPrediction("ses", ses.level);
                    }
                    // Seasonal naive: actual value 24 h earlier, must be at or before origin.
                    const std::time_t seasonalTime =
                        targetTime - static_cast<std::time_t>(period) * binSeconds;
                    const auto seasonalIt = indexByTime.find(seasonalTime);
                    if (seasonalIt != indexByTime.end() &&
                        seasonalIt->second <= static_cast<std::size_t>(globalOrigin)) {
                        addPrediction("seasonal_naive", series.points[seasonalIt->second].value);
                    }
                    if (!sarimaPath.empty() && h <= static_cast<int>(sarimaPath.size())) {
                        addPrediction("sarima", sarimaPath[static_cast<std::size_t>(h - 1)]);
                    }
                    addPrediction("profile", profileForecastAt(profile, targetTime));
                }
            }
        }

        for (const auto& [key, accumulator] : accumulators) {
            if (accumulator.absErrors.empty()) {
                continue;
            }
            ModelScore score;
            score.method = key.first;
            score.horizonMinutes = key.second;
            accumulator.fill(score);
            result.scores.push_back(score);
        }
        // Always expose all method/horizon rows, even if a method produced no samples.
        for (const auto& method : methods) {
            for (const int h : horizonBins) {
                findScore(result.scores, method, h * binMinutes);
            }
        }
    }

    if (includeProfileDaily && series.points.size() > static_cast<std::size_t>(period)) {
        std::map<std::time_t, std::vector<Point>> byDay;
        for (const auto& point : series.points) {
            byDay[dayStart(point.time)].push_back(point);
        }
        const int completeThreshold = std::max(1, period * 8 / 10);
        double absSum = 0.0;
        int daysUsed = 0;
        for (const auto& [day, dayPoints] : byDay) {
            std::vector<Point> prior;
            for (const auto& point : series.points) {
                if (point.time < day) {
                    prior.push_back(point);
                } else {
                    break;
                }
            }
            if (prior.size() < static_cast<std::size_t>(period) + 6) {
                continue;
            }
            if (static_cast<int>(dayPoints.size()) < completeThreshold) {
                continue;
            }
            // Recent window: tail of the continuous run ending just before this day.
            std::vector<Point> recent;
            std::time_t previous = 0;
            bool contiguous = false;
            for (auto it = prior.rbegin(); it != prior.rend(); ++it) {
                if (previous != 0 && previous - it->time > binSeconds * 3 / 2) {
                    break;
                }
                recent.push_back(*it);
                contiguous = true;
                previous = it->time;
                if (recent.size() >= static_cast<std::size_t>(period)) {
                    break;
                }
            }
            if (!contiguous) {
                continue;
            }
            std::reverse(recent.begin(), recent.end());
            const ProfileModel model = fitProfile(prior, recent, binMinutes, period);
            double predictedSum = 0.0;
            for (int hour = 0; hour < 24; ++hour) {
                const std::time_t t = addMinutes(day, hour * 60);
                predictedSum += profileForecastAt(model, t);
            }
            const double predictedDayMean = predictedSum / 24.0;
            double actualSum = 0.0;
            for (const auto& point : dayPoints) {
                actualSum += point.value;
            }
            const double actualDayMean = actualSum / static_cast<double>(dayPoints.size());
            absSum += std::abs(predictedDayMean - actualDayMean);
            ++daysUsed;
        }
        if (daysUsed > 0) {
            result.profileDailyMae = absSum / static_cast<double>(daysUsed);
            result.profileDailyDays = daysUsed;
        }
    }
    return result;
}

const ModelScore* findScoreConst(const std::vector<ModelScore>& scores, const std::string& method,
                                 int horizon) {
    for (const auto& score : scores) {
        if (score.method == method && score.horizonMinutes == horizon && score.samples > 0) {
            return &score;
        }
    }
    return nullptr;
}

int nearestHorizon(const std::vector<ModelScore>& scores, int horizonMinutes) {
    int best = 0;
    int bestDelta = std::numeric_limits<int>::max();
    for (const auto& score : scores) {
        if (score.samples <= 0) {
            continue;
        }
        const int delta = std::abs(score.horizonMinutes - horizonMinutes);
        if (delta < bestDelta) {
            bestDelta = delta;
            best = score.horizonMinutes;
        }
    }
    return best;
}

double forecastCapacity(const AppSettings& settings, const std::string& zone) {
    if (zone.empty()) {
        return settings.capacity.total;
    }
    const auto found = settings.capacity.zones.find(zone);
    if (found != settings.capacity.zones.end()) {
        return found->second;
    }
    return settings.capacity.total;
}

void appendUnique(std::vector<std::string>& target, const std::string& warning) {
    if (std::find(target.begin(), target.end(), warning) == target.end()) {
        target.push_back(warning);
    }
}

void classifyReliability(ForecastResult& result, const std::vector<Point>& tail,
                         const ProfileModel& profile, int period, const AppSettings& settings,
                         std::time_t target, double backtestMae) {
    const int n = static_cast<int>(tail.size());
    const bool weekend = dayOfWeek(target) == 0 || dayOfWeek(target) == 6;
    const int targetDow = dayOfWeek(target);
    const bool weekdayKnown = profile.weekdayDays[static_cast<std::size_t>(targetDow)] >= 2;

    if (n < settings.forecast.minHistoryBins) {
        result.warnings.push_back(
            "История короче рекомендуемого минимума (" + std::to_string(n) + " из " +
            std::to_string(settings.forecast.minHistoryBins) +
            " бинов): надёжность прогноза снижена.");
    }
    bool hasWeekend = false;
    for (const auto& point : tail) {
        if (dayOfWeek(point.time) == 0 || dayOfWeek(point.time) == 6) {
            hasWeekend = true;
            break;
        }
    }
    if (weekend && !hasWeekend) {
        result.warnings.push_back(
            "В истории нет наблюдений за выходные: прогноз на " + weekdayNameRu(targetDow) +
            " переносит будний профиль и не отражает изученную закономерность выходных.");
    } else if (!weekdayKnown) {
        result.warnings.push_back(
            "Для дня недели «" + weekdayNameRu(targetDow) + "» меньше двух полных дней "
            "наблюдений: используется средний профиль без поправки на день недели.");
    }
    if (profile.levelAdjust > 1.25 || profile.levelAdjust < 0.75) {
        result.warnings.push_back("Недавний уровень заметно отличается от среднего профиля; "
                                  "прогноз масштабирован по последним суткам.");
    }

    int points = 0;
    if (n >= settings.forecast.minHistoryBins) points += 1;
    if (weekdayKnown) points += 1;
    if (!weekend || hasWeekend) points += 1;
    double meanLevel = 0.0;
    for (const auto& point : tail) {
        meanLevel += point.value;
    }
    meanLevel = tail.empty() ? 0.0 : meanLevel / static_cast<double>(tail.size());
    if (std::isfinite(backtestMae) && meanLevel > 1e-6 && backtestMae / meanLevel < 0.35) {
        points += 1;
    }
    if (weekend && !hasWeekend) {
        points = std::min(points, 1);
    }
    if (n < period / 2) {
        points = 0;
    }
    if (points >= 4) {
        result.reliability = "high";
    } else if (points >= 2) {
        result.reliability = "medium";
    } else {
        result.reliability = "low";
    }
}

}  // namespace

std::string ForecastEngine::methodLabel(const std::string& method) {
    if (method == "persistence") return "Persistence (последнее значение)";
    if (method == "ma") return "Скользящее среднее (1 час)";
    if (method == "ses") return "SES (экспоненциальное сглаживание)";
    if (method == "seasonal_naive") return "Seasonal naive (сутки назад)";
    if (method == "sarima") return "SARIMA(1,0,1)(0,1,0)";
    if (method == "profile") return "Сезонный профиль (сутки × день недели)";
    return method.empty() ? "—" : method;
}

std::string ForecastEngine::reliabilityLabel(const std::string& reliability) {
    if (reliability == "high") return "высокая";
    if (reliability == "medium") return "средняя";
    if (reliability == "low") return "низкая";
    return "—";
}

std::string ForecastEngine::statusLabel(const std::string& status) {
    if (status == "ok") return "Прогноз построен";
    if (status == "degraded") return "Прогноз построен с ограничениями";
    if (status == "limited") return "Горизонт ограничен";
    if (status == "insufficient") return "Недостаточно данных";
    return status.empty() ? "—" : status;
}

ForecastEngine::ForecastEngine(const AppSettings& settings) : settings_(settings) {
}

ForecastResult ForecastEngine::forecastPoint(const std::vector<FrameObservation>& observations,
                                             const std::string& zone, std::time_t target) {
    ForecastResult result;
    result.mode = "point";
    result.targetZone = zone;
    result.target = target;

    const int binMinutes = std::max(1, settings_.forecast.binMinutes);
    const int period = std::max(1, settings_.forecast.seasonalPeriod);
    const std::time_t binSeconds = static_cast<std::time_t>(binMinutes) * 60;

    const Series series = extractSeries(observations, zone, binMinutes);
    const std::vector<Point> tail = tailSegment(series.points, binMinutes);
    if (series.points.empty() || tail.empty()) {
        result.ok = false;
        result.status = "insufficient";
        result.message = "Нет данных для прогноза. Обработайте фотографии или импортируйте историю.";
        return result;
    }
    result.origin = tail.back().time;
    result.historyBins = static_cast<int>(tail.size());
    result.historyDays = static_cast<double>(result.origin - tail.front().time) / 86400.0;

    const auto quality = Analytics::assessQuality(observations, settings_, 1);
    result.coveragePercent = quality.coveragePercent;
    result.completeDays = quality.completeDays;

    if (target <= result.origin) {
        result.ok = false;
        result.status = "insufficient";
        result.message = "Выбранное время (" + formatDateTimeRu(target) +
                         ") не позже последнего наблюдения (" + formatDateTimeRu(result.origin) +
                         "). Выберите будущее время.";
        return result;
    }
    const double horizonHours =
        static_cast<double>(target - result.origin) / 3600.0;
    result.horizonHours = horizonHours;
    result.horizonBins = static_cast<int>(std::max<std::int64_t>(1, std::llround(
        static_cast<double>(target - result.origin) / static_cast<double>(binSeconds))));
    if (horizonHours > static_cast<double>(settings_.forecast.maxHorizonDays) * 24.0) {
        result.ok = false;
        result.status = "limited";
        result.message = "Горизонт " + std::to_string(static_cast<int>(horizonHours / 24.0)) +
                         " сут. превышает допустимый максимум " +
                         std::to_string(settings_.forecast.maxHorizonDays) +
                         " сут. Выберите более близкую дату.";
        result.reliability = "low";
        return result;
    }

    const BacktestResult backtest =
        runBacktest(series, tail, binMinutes, period, settings_.forecast.sarimaEnabled,
                    settings_.forecast.backtestStepMinutes, false);
    result.scores = backtest.scores;

    const int horizonMinutes = static_cast<int>(std::llround(horizonHours * 60.0));

    const ProfileModel profile =
        fitProfile(series.points, tail, binMinutes, period);
    if (!profile.valid) {
        result.ok = false;
        result.status = "insufficient";
        result.message = "Недостаточно данных для построения сезонного профиля.";
        return result;
    }

    const int steps = std::max(1, result.horizonBins);
    const bool shortHorizon =
        horizonHours <= static_cast<double>(settings_.forecast.shortHorizonHours);
    const int band = nearestHorizon(result.scores, horizonMinutes);

    double prediction = 0.0;
    double intervalMae = -1.0;
    std::string method;
    if (!shortHorizon) {
        method = "profile";
        prediction = profile.predict(target);
        const auto* dailyScore = findScoreConst(result.scores, "profile", band);
        intervalMae = dailyScore != nullptr ? dailyScore->mae : -1.0;
    } else {
        // Pick the best validated method at the nearest backtest horizon.
        struct Candidate {
            std::string method;
            double mae = std::numeric_limits<double>::infinity();
        };
        std::vector<Candidate> candidates;
        if (band > 0) {
            for (const auto& name : {"persistence", "ma", "ses", "seasonal_naive", "sarima", "profile"}) {
                if (std::string(name) == "sarima" && !settings_.forecast.sarimaEnabled) {
                    continue;
                }
                if (const auto* score = findScoreConst(result.scores, name, band)) {
                    candidates.push_back({name, score->mae});
                }
            }
        }
        std::string bestMethod;
        double bestMae = std::numeric_limits<double>::infinity();
        for (const auto& candidate : candidates) {
            if (candidate.mae < bestMae) {
                bestMae = candidate.mae;
                bestMethod = candidate.method;
            }
        }
        if (bestMethod.empty()) {
            bestMethod = "profile";
        }
        method = bestMethod;
        intervalMae = bestMae;

        if (method == "persistence") {
            prediction = tail.back().value;
        } else if (method == "ma") {
            const std::size_t window = std::min<std::size_t>(6, tail.size());
            double sum = 0.0;
            for (std::size_t i = tail.size() - window; i < tail.size(); ++i) {
                sum += tail[i].value;
            }
            prediction = sum / static_cast<double>(window);
        } else if (method == "ses") {
            const SesFit ses = fitSes(tail);
            prediction = ses.valid ? ses.level : tail.back().value;
        } else if (method == "seasonal_naive") {
            const std::time_t seasonalTime = target - static_cast<std::time_t>(period) * binSeconds;
            const Point* found = nullptr;
            for (const auto& point : series.points) {
                if (point.time == seasonalTime) {
                    found = &point;
                    break;
                }
            }
            if (found != nullptr) {
                prediction = found->value;
            } else {
                result.warnings.push_back("Значение сутки назад для выбранного слота отсутствует: "
                                          "использован сезонный профиль.");
                method = "profile";
                prediction = profile.predict(target);
            }
        } else if (method == "sarima") {
            const ArmaFit arma = fitArma(tail, period);
            const std::vector<double> path = sarimaForecast(tail, arma, steps);
            if (!path.empty() && static_cast<int>(path.size()) >= steps) {
                prediction = path[static_cast<std::size_t>(steps - 1)];
            } else {
                result.warnings.push_back("SARIMA не идентифицировалась на доступной истории: "
                                          "использован сезонный профиль.");
                method = "profile";
                prediction = profile.predict(target);
            }
        } else {
            method = "profile";
            prediction = profile.predict(target);
        }
        if (method != bestMethod) {
            const auto* alt = findScoreConst(result.scores, method, band);
            if (alt != nullptr) {
                intervalMae = alt->mae;
            }
        }
    }

    prediction = std::max(0.0, prediction);

    result.ok = true;
    result.method = method;
    result.value = prediction;
    const double baseLevel = meanValue(series);
    if (intervalMae < 0.0 || !std::isfinite(intervalMae)) {
        intervalMae = std::max(1.0, 0.25 * std::max(prediction, baseLevel));
    }
    intervalMae = std::max(intervalMae, 0.02 * std::max(1.0, baseLevel));
    const double halfWidth = 1.28 * intervalMae;
    result.lower = std::max(0.0, prediction - halfWidth);
    result.upper = prediction + halfWidth;
    const double capacity = forecastCapacity(settings_, zone);
    result.occupancyPercent = Analytics::occupancyPercent(prediction, capacity);

    // Zone breakdown using the same profile approach per zone.
    std::set<std::string> zoneNames;
    for (const auto& name : settings_.capacity.zones) {
        zoneNames.insert(name.first);
    }
    for (const auto& observation : observations) {
        for (const auto& entry : observation.zoneCounts) {
            zoneNames.insert(entry.first);
        }
    }
    for (const auto& name : zoneNames) {
        if (!zone.empty() && name != zone) {
            continue;
        }
        const Series zoneSeries = (name == zone && !zone.empty())
                                      ? series
                                      : extractSeries(observations, name, binMinutes);
        if (zoneSeries.points.empty()) {
            continue;
        }
        const std::vector<Point> zoneTail = tailSegment(zoneSeries.points, binMinutes);
        if (zoneTail.empty()) {
            continue;
        }
        const ProfileModel zoneProfile = fitProfile(zoneSeries.points, zoneTail, binMinutes, period);
        const double zonePrediction = zoneProfile.valid ? zoneProfile.predict(target) : 0.0;
        result.zoneValues[name] = zonePrediction;
        const auto capIt = settings_.capacity.zones.find(name);
        const double zoneCapacity = capIt != settings_.capacity.zones.end()
                                        ? capIt->second
                                        : settings_.capacity.total;
        result.zoneOccupancyPercent[name] =
            Analytics::occupancyPercent(zonePrediction, zoneCapacity);
    }
    if (!zone.empty()) {
        result.zoneValues[zone] = prediction;
        result.zoneOccupancyPercent[zone] = result.occupancyPercent;
    }

    classifyReliability(result, tail, profile, period, settings_, target, intervalMae);
    if (result.reliability == "low") {
        appendUnique(result.warnings, "Надёжность прогноза низкая: интерпретируйте значение "
                                      "как ориентир, а не как точную оценку.");
    }
    result.status = result.warnings.empty() && result.reliability != "low" ? "ok" : "degraded";
    return result;
}

ForecastResult ForecastEngine::forecastWeek(const std::vector<FrameObservation>& observations,
                                            const std::string& zone, std::time_t startDate) {
    ForecastResult result;
    result.mode = "daily";
    result.targetZone = zone;
    result.target = dayStart(startDate);

    const int binMinutes = std::max(1, settings_.forecast.binMinutes);
    const int period = std::max(1, settings_.forecast.seasonalPeriod);

    const Series series = extractSeries(observations, zone, binMinutes);
    const std::vector<Point> tail = tailSegment(series.points, binMinutes);
    if (series.points.empty() || tail.empty()) {
        result.ok = false;
        result.status = "insufficient";
        result.message = "Нет данных для прогноза. Обработайте фотографии или импортируйте историю.";
        return result;
    }
    result.origin = tail.back().time;
    result.historyBins = static_cast<int>(tail.size());
    result.historyDays = static_cast<double>(result.origin - tail.front().time) / 86400.0;

    const auto quality = Analytics::assessQuality(observations, settings_, 1);
    result.coveragePercent = quality.coveragePercent;
    result.completeDays = quality.completeDays;

    const std::time_t weekEnd = addDays(result.target, 7);
    if (weekEnd <= result.origin) {
        result.ok = false;
        result.status = "insufficient";
        result.message = "Выбранная неделя (" + formatDate(result.target) + " — " +
                         formatDate(addDays(result.target, 6)) +
                         ") полностью лежит в прошлом. Выберите дату после последнего наблюдения (" +
                         formatDateTimeRu(result.origin) + ").";
        return result;
    }
    const double endHorizonDays = static_cast<double>(weekEnd - result.origin) / 86400.0;
    if (endHorizonDays > static_cast<double>(settings_.forecast.maxHorizonDays) + 1.0) {
        result.ok = false;
        result.status = "limited";
        result.message = "Недельный прогноз с " + formatDate(result.target) +
                         " выходит за допустимый горизонт " +
                         std::to_string(settings_.forecast.maxHorizonDays) +
                         " сут. от последних данных (" + formatDateTimeRu(result.origin) +
                         "). Выберите более раннюю дату.";
        result.reliability = "low";
        return result;
    }
    if (result.target < dayStart(result.origin)) {
        appendUnique(result.warnings, "Часть выбранной недели уже входит в историю: показаны "
                                      "прогнозные оценки профиля на все 7 дней.");
    }
    const double startHorizonHours = static_cast<double>(result.target > result.origin
                                                             ? result.target - result.origin
                                                             : 0) / 3600.0;
    result.horizonHours = startHorizonHours;

    const BacktestResult backtest =
        runBacktest(series, tail, binMinutes, period, settings_.forecast.sarimaEnabled,
                    settings_.forecast.backtestStepMinutes, true);
    result.scores = backtest.scores;

    const ProfileModel profile = fitProfile(series.points, tail, binMinutes, period);
    if (!profile.valid) {
        result.ok = false;
        result.status = "insufficient";
        result.message = "Недостаточно данных для построения сезонного профиля.";
        return result;
    }

    const double capacity = forecastCapacity(settings_, zone);
    struct ZoneProfile {
        std::string name;
        ProfileModel model;
        double capacity = 0.0;
    };
    std::vector<ZoneProfile> zoneProfiles;
    for (const auto& entry : settings_.capacity.zones) {
        const Series zoneSeries = extractSeries(observations, entry.first, binMinutes);
        if (zoneSeries.points.empty()) {
            continue;
        }
        const std::vector<Point> zoneTail = tailSegment(zoneSeries.points, binMinutes);
        if (zoneTail.empty()) {
            continue;
        }
        ZoneProfile zp;
        zp.name = entry.first;
        zp.model = fitProfile(zoneSeries.points, zoneTail, binMinutes, period);
        zp.capacity = entry.second;
        zoneProfiles.push_back(std::move(zp));
    }

    // Daily error estimate from profile backtest; fall back to hourly RMSE scaled to day mean.
    double dailyMae = backtest.profileDailyMae;
    if (dailyMae < 0.0) {
        const int shortBand = nearestHorizon(result.scores, 240);
        const auto* score = shortBand > 0 ? findScoreConst(result.scores, "profile", shortBand)
                                          : nullptr;
        const double level = meanValue(series);
        dailyMae = score != nullptr ? score->mae * 0.75
                                    : std::max(1.0, 0.25 * std::max(1.0, level));
    }
    if (backtest.profileDailyDays < 2) {
        appendUnique(result.warnings,
                     "Суточная ошибка профиля оценена менее чем на двух полных днях: "
                     "границы интервалов приблизительные.");
    }
    // Minimal uncertainty floor (2% of the average level) so intervals stay informative
    // even when the backtest happens to hit a perfectly periodic artificial series.
    dailyMae = std::max(dailyMae, 0.02 * std::max(1.0, meanValue(series)));

    std::array<bool, 7> warnedWeekday{};
    double valueSum = 0.0;
    for (int dayIndex = 0; dayIndex < 7; ++dayIndex) {
        const std::time_t day = addDays(result.target, dayIndex);
        const int dow = dayOfWeek(day);
        DailyForecast daily;
        daily.dayStart = day;
        daily.weekdayKnown = profile.weekdayDays[static_cast<std::size_t>(dow)] >= 2;

        double hourSum = 0.0;
        double hourMax = 0.0;
        int busiestHour = 0;
        std::map<std::string, double> zoneHourSum;
        for (int hour = 0; hour < 24; ++hour) {
            const std::time_t time = addMinutes(day, hour * 60);
            ForecastPoint point;
            point.time = time;
            point.value = profile.predict(time);
            double hourHalfWidth = 1.28 * dailyMae;
            point.lower = std::max(0.0, point.value - hourHalfWidth);
            point.upper = point.value + hourHalfWidth;
            point.occupancyPercent = Analytics::occupancyPercent(point.value, capacity);
            hourSum += point.value;
            if (hour == 0 || point.value > hourMax) {
                hourMax = point.value;
                busiestHour = hour;
            }
            for (const auto& zp : zoneProfiles) {
                const double zoneValue = zp.model.valid ? zp.model.predict(time) : 0.0;
                point.zones[zp.name] = zoneValue;
                point.zoneOccupancyPercent[zp.name] =
                    Analytics::occupancyPercent(zoneValue, zp.capacity);
                zoneHourSum[zp.name] += zoneValue;
            }
            result.hourly.push_back(std::move(point));
        }
        daily.value = hourSum / 24.0;
        daily.maxValue = hourMax;
        daily.busiestHour = busiestHour;
        const double halfWidth = 1.28 * dailyMae;
        daily.lower = std::max(0.0, daily.value - halfWidth);
        daily.upper = daily.value + halfWidth;
        daily.occupancyPercent = Analytics::occupancyPercent(daily.value, capacity);
        daily.maxOccupancyPercent = Analytics::occupancyPercent(daily.maxValue, capacity);
        daily.weekdayKnown = profile.weekdayDays[static_cast<std::size_t>(dow)] >= 2;
        for (const auto& zp : zoneProfiles) {
            daily.zoneMean[zp.name] = zoneHourSum[zp.name] / 24.0;
        }
        const bool weekend = dow == 0 || dow == 6;
        bool hasWeekend = false;
        for (const auto& point : tail) {
            if (dayOfWeek(point.time) == 0 || dayOfWeek(point.time) == 6) {
                hasWeekend = true;
                break;
            }
        }
        if (!daily.weekdayKnown) {
            daily.reliability = weekend && !hasWeekend ? "low" : "medium";
        } else {
            daily.reliability = "high";
        }
        if (static_cast<int>(tail.size()) < settings_.forecast.minHistoryBins ||
            backtest.profileDailyDays < 2) {
            if (daily.reliability == "high") {
                daily.reliability = "medium";
            } else if (daily.reliability == "medium" && weekend) {
                daily.reliability = "low";
            }
        }
        if (!daily.weekdayKnown && !warnedWeekday[static_cast<std::size_t>(dow)] && !weekend) {
            warnedWeekday[static_cast<std::size_t>(dow)] = true;
            appendUnique(result.warnings,
                         "Для дня недели «" + weekdayNameRu(dow) +
                             "» меньше двух полных дней наблюдений — используется средний "
                             "профиль без поправки на день недели.");
        }
        if (weekend && !hasWeekend) {
            appendUnique(result.warnings,
                         "В истории нет данных за выходные (суббот и воскресений): прогноз на " +
                             std::string(dow == 0 ? "воскресенье" : "субботу") +
                             " получен переносом буднего профиля (день недели не изучен), "
                             "надёжность снижена.");
        }
        valueSum += daily.value;
        result.daily.push_back(std::move(daily));
    }
    result.value = valueSum / 7.0;
    const double aggregateHalfWidth = 1.28 * dailyMae / std::sqrt(7.0);
    result.lower = std::max(0.0, result.value - aggregateHalfWidth);
    result.upper = result.value + aggregateHalfWidth;
    result.occupancyPercent = Analytics::occupancyPercent(result.value, capacity);
    result.method = "profile";

    if (static_cast<int>(tail.size()) < settings_.forecast.minHistoryBins) {
        appendUnique(result.warnings,
                     "История короче рекомендуемого минимума (" + std::to_string(tail.size()) +
                         " из " + std::to_string(settings_.forecast.minHistoryBins) +
                         " бинов): недельный прогноз менее надёжен.");
    }
    if (quality.coveragePercent < 85.0) {
        appendUnique(result.warnings,
                     "Покрытие истории " + std::to_string(static_cast<int>(quality.coveragePercent)) +
                         "%: в данных есть пропуски, профиль может быть смещён.");
    }

    // Overall reliability: majority of days and history sufficiency.
    int highDays = 0;
    int mediumDays = 0;
    int lowDays = 0;
    for (const auto& day : result.daily) {
        if (day.reliability == "high") ++highDays;
        else if (day.reliability == "medium") ++mediumDays;
        else ++lowDays;
    }
    if (highDays >= 5 && static_cast<int>(tail.size()) >= settings_.forecast.minHistoryBins) {
        result.reliability = "high";
    } else if (lowDays >= 3 || static_cast<int>(tail.size()) < period / 2) {
        result.reliability = "low";
    } else {
        result.reliability = "medium";
    }
    if (result.reliability == "low") {
        appendUnique(result.warnings, "Итоговая надёжность недельного прогноза низкая: "
                                      "используйте значения как ориентир.");
    }
    result.ok = true;
    result.status = result.warnings.empty() && result.reliability != "low" ? "ok" : "degraded";
    return result;
}

}  // namespace parking
