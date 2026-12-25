#include "parking/HistoryImport.hpp"

#include "parking/Sha256.hpp"
#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace parking {
namespace {

using CsvTable = std::vector<std::vector<std::string>>;

std::string trim(std::string value) {
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    return value;
}

CsvTable parseCsv(std::istream& input) {
    CsvTable rows;
    std::vector<std::string> row;
    std::string field;
    bool inQuotes = false;
    bool fieldStarted = false;
    char c = 0;
    while (input.get(c)) {
        if (inQuotes) {
            if (c == '"') {
                if (input.peek() == '"') {
                    input.get(c);
                    field.push_back('"');
                } else {
                    inQuotes = false;
                }
            } else {
                field.push_back(c);
            }
            continue;
        }
        if (c == '"' && field.empty()) {
            inQuotes = true;
            fieldStarted = true;
        } else if (c == ',') {
            row.push_back(field);
            field.clear();
            fieldStarted = true;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && input.peek() == '\n') {
                input.get(c);
            }
            if (fieldStarted || !field.empty() || !row.empty()) {
                row.push_back(field);
                if (!(row.size() == 1 && row[0].empty())) {
                    rows.push_back(row);
                }
            }
            row.clear();
            field.clear();
            fieldStarted = false;
        } else {
            field.push_back(c);
            fieldStarted = true;
        }
    }
    if (fieldStarted || !field.empty() || !row.empty()) {
        row.push_back(field);
        if (!(row.size() == 1 && row[0].empty())) {
            rows.push_back(row);
        }
    }
    return rows;
}

int findColumn(const std::vector<std::string>& header, const std::string& name) {
    for (std::size_t i = 0; i < header.size(); ++i) {
        if (header[i] == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int parseInt(const std::string& text, int fallback = 0) {
    if (text.empty()) {
        return fallback;
    }
    try {
        return std::stoi(text);
    } catch (const std::exception&) {
        try {
            return static_cast<int>(std::lround(std::stod(text)));
        } catch (const std::exception&) {
            return fallback;
        }
    }
}

std::optional<double> parsePositiveDouble(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
    try {
        const double value = std::stod(text);
        if (std::isfinite(value) && value > 0.0) {
            return value;
        }
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

struct ConfidenceAccumulator {
    double sum = 0.0;
    int count = 0;
    int low = 0;
};

std::unordered_map<std::string, ConfidenceAccumulator> readDetectionsConfidence(
    const std::filesystem::path& path, double lowThreshold) {
    std::unordered_map<std::string, ConfidenceAccumulator> result;
    if (path.empty() || !std::filesystem::exists(path)) {
        return result;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return result;
    }
    CsvTable table = parseCsv(input);
    if (table.size() < 2) {
        return result;
    }
    const auto& header = table.front();
    const int filenameIndex = findColumn(header, "filename");
    const int confidenceIndex = findColumn(header, "confidence");
    if (filenameIndex < 0 || confidenceIndex < 0) {
        return result;
    }
    for (std::size_t r = 1; r < table.size(); ++r) {
        const auto& row = table[r];
        if (static_cast<std::size_t>(filenameIndex) >= row.size() ||
            static_cast<std::size_t>(confidenceIndex) >= row.size()) {
            continue;
        }
        const auto confidence = parsePositiveDouble(row[static_cast<std::size_t>(confidenceIndex)]);
        if (!confidence) {
            continue;
        }
        auto& item = result[row[static_cast<std::size_t>(filenameIndex)]];
        item.sum += *confidence;
        ++item.count;
        if (*confidence < lowThreshold) {
            ++item.low;
        }
    }
    return result;
}

std::string buildFlags(const FrameObservation& observation, bool confidenceKnown,
                       const AppSettings& settings) {
    std::vector<std::string> flags;
    flags.push_back("imported_csv");
    if (!confidenceKnown) {
        flags.push_back("confidence_unknown");
    } else {
        if (observation.meanConfidence < settings.quality.lowConfidence) {
            flags.push_back("low_confidence");
        }
        if (observation.lowConfidenceRatio > settings.quality.lowConfidenceRatio) {
            flags.push_back("many_low_confidence");
        }
    }
    const int hour = hourOfDay(observation.capturedEpoch);
    if (observation.total == 0 && hour >= 7 && hour <= 19) {
        flags.push_back("zero_daytime");
    }
    std::ostringstream out;
    for (std::size_t i = 0; i < flags.size(); ++i) {
        if (i > 0) {
            out << ';';
        }
        out << flags[i];
    }
    return out.str();
}

}  // namespace

ImportResult importOccupancyCsv(Database& database, const AppSettings& settings,
                               const ImportOptions& options) {
    ImportResult result;
    try {
        if (options.csvPath.empty() || !std::filesystem::exists(options.csvPath)) {
            throw std::runtime_error("Файл occupancy.csv не найден: " + options.csvPath.u8string());
        }
        std::ifstream input(options.csvPath, std::ios::binary);
        if (!input) {
            throw std::runtime_error("Не удалось открыть: " + options.csvPath.u8string());
        }
        CsvTable table = parseCsv(input);
        if (table.empty()) {
            throw std::runtime_error("CSV пуст");
        }
        std::vector<std::string> header = table.front();
        if (!header.empty() && header.front().size() >= 3 &&
            static_cast<unsigned char>(header.front()[0]) == 0xEF &&
            static_cast<unsigned char>(header.front()[1]) == 0xBB &&
            static_cast<unsigned char>(header.front()[2]) == 0xBF) {
            header.front().erase(0, 3);
        }
        for (auto& name : header) {
            name = trim(name);
        }

        const int filenameIndex = findColumn(header, "filename");
        const int timestampIndex = findColumn(header, "timestamp");
        const int totalIndex = findColumn(header, "total");
        const int excludedIndex = findColumn(header, "excluded");
        const int outsideIndex = findColumn(header, "outside");
        if (filenameIndex < 0 || (totalIndex < 0)) {
            throw std::runtime_error("В CSV должны быть колонки filename и total");
        }
        std::set<std::string> known = {"timestamp", "filename", "total", "excluded", "outside"};
        std::vector<std::pair<int, std::string>> zoneColumns;
        for (std::size_t i = 0; i < header.size(); ++i) {
            if (known.find(header[i]) == known.end() && !header[i].empty()) {
                zoneColumns.emplace_back(static_cast<int>(i), header[i]);
            }
        }
        if (zoneColumns.empty() && totalIndex < 0) {
            throw std::runtime_error("В CSV нет ни total, ни зон");
        }

        const auto detections =
            readDetectionsConfidence(options.detectionsPath, settings.quality.lowConfidence);

        DetectorVersion version;
        version.name = options.label;
        version.path = options.modelPath.empty() ? options.csvPath.u8string() : options.modelPath.u8string();
        if (!options.modelPath.empty() && std::filesystem::exists(options.modelPath)) {
            version.sha256 = sha256File(options.modelPath);
            version.createdAt = formatIso(now());
        } else {
            version.sha256 = sha256Bytes("import:" + options.csvPath.u8string() + ":" + options.label);
        }
        if (version.name.empty()) {
            version.name = "Импорт: " + options.csvPath.parent_path().filename().u8string();
        }
        version.paramsJson = options.modelParamsJson;
        version.qualityNote = options.qualityNote.empty() ? settings.quality.detectorNote
                                                          : options.qualityNote;

        database.exec("BEGIN IMMEDIATE;");
        try {
            result.detectorVersionId = database.upsertDetectorVersion(version);

            BatchRecord batch;
            batch.startedAt = formatIso(now());
            batch.sourceDir = options.csvPath.parent_path().u8string();
            batch.outputDir = options.csvPath.parent_path().u8string();
            batch.detectorVersionId = result.detectorVersionId;
            batch.status = "importing";
            batch.imagesTotal = static_cast<int>(table.size() - 1);
            batch.modelInfo = "CSV import; " + version.name;
            batch.note = "Импорт " + options.csvPath.filename().u8string();
            result.batchId = database.beginBatch(batch);

            int skipped = 0;
            for (std::size_t r = 1; r < table.size(); ++r) {
                const auto& row = table[r];
                ++result.rowsRead;
                if (static_cast<std::size_t>(filenameIndex) >= row.size()) {
                    ++skipped;
                    continue;
                }
                FrameObservation observation;
                observation.imageName = trim(row[static_cast<std::size_t>(filenameIndex)]);
                if (observation.imageName.empty()) {
                    ++skipped;
                    continue;
                }
                std::optional<std::time_t> captured = parseCaptureTime(observation.imageName);
                const bool captureTimeFromFilename = captured.has_value();
                if (!captured && timestampIndex >= 0 &&
                    static_cast<std::size_t>(timestampIndex) < row.size()) {
                    captured = parseTimestampText(trim(row[static_cast<std::size_t>(timestampIndex)]));
                }
                if (!captured) {
                    result.warnings.push_back("Пропущено время для " + observation.imageName);
                    ++skipped;
                    continue;
                }
                observation.capturedEpoch = *captured;
                observation.capturedAt = formatIso(*captured);
                observation.imagePath =
                    (options.csvPath.parent_path() / std::filesystem::u8path(observation.imageName)).u8string();
                observation.excluded =
                    excludedIndex >= 0 && static_cast<std::size_t>(excludedIndex) < row.size()
                        ? parseInt(row[static_cast<std::size_t>(excludedIndex)])
                        : 0;
                observation.outside =
                    outsideIndex >= 0 && static_cast<std::size_t>(outsideIndex) < row.size()
                        ? parseInt(row[static_cast<std::size_t>(outsideIndex)])
                        : 0;
                int zoneSum = 0;
                for (const auto& [index, name] : zoneColumns) {
                    const int value = static_cast<std::size_t>(index) < row.size()
                                          ? parseInt(row[static_cast<std::size_t>(index)])
                                          : 0;
                    observation.zoneCounts[name] = value;
                    zoneSum += value;
                }
                if (totalIndex >= 0 && static_cast<std::size_t>(totalIndex) < row.size()) {
                    observation.total = parseInt(row[static_cast<std::size_t>(totalIndex)]);
                } else {
                    observation.total = zoneSum;
                }
                if (observation.total < 0) {
                    observation.total = 0;
                }
                if (observation.total == 0 && zoneSum > 0) {
                    observation.total = zoneSum;
                }

                const auto confIt = detections.find(observation.imageName);
                const bool confidenceKnown = confIt != detections.end() && confIt->second.count > 0;
                if (confidenceKnown) {
                    observation.meanConfidence =
                        confIt->second.sum / static_cast<double>(confIt->second.count);
                    observation.lowConfidenceRatio =
                        static_cast<double>(confIt->second.low) / static_cast<double>(confIt->second.count);
                }
                observation.qualityFlags = buildFlags(observation, confidenceKnown, settings);
                if (!captureTimeFromFilename) {
                    if (!observation.qualityFlags.empty()) observation.qualityFlags += ';';
                    observation.qualityFlags += "capture_time_from_legacy_timestamp";
                }

                if (database.observationExists(observation.imageName, observation.capturedEpoch,
                                               result.detectorVersionId)) {
                    ++result.duplicatesUpdated;
                }
                database.upsertObservation(observation, result.batchId, result.detectorVersionId);
                ++result.framesImported;
            }
            result.skipped = skipped;
            database.finishBatch(result.batchId, "completed", result.framesImported, skipped,
                                 "Импортировано строк: " + std::to_string(result.framesImported));
            if (options.makeActive || database.activeDetectorVersion() == 0) {
                database.setActiveDetectorVersion(result.detectorVersionId);
            }
            database.exec("COMMIT;");
        } catch (...) {
            try {
                database.exec("ROLLBACK;");
            } catch (...) {
            }
            throw;
        }
        result.ok = true;
    } catch (const std::exception& error) {
        result.ok = false;
        result.error = error.what();
    }
    return result;
}

}  // namespace parking
