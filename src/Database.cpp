#include "parking/Database.hpp"

#include "parking/TimeUtils.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace parking {
namespace {

class Statement {
public:
    Statement(sqlite3* db, const std::string& sql) : db_(db) {
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt_, nullptr) != SQLITE_OK) {
            throw std::runtime_error("SQLite prepare failed: " + std::string(sqlite3_errmsg(db_)) +
                                     " | " + sql);
        }
    }

    ~Statement() {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
        }
    }

    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void bindInt(int index, int value) {
        check(sqlite3_bind_int(stmt_, index, value), "bind int");
    }

    void bindInt64(int index, std::int64_t value) {
        check(sqlite3_bind_int64(stmt_, index, static_cast<sqlite3_int64>(value)), "bind int64");
    }

    void bindDouble(int index, double value) {
        check(sqlite3_bind_double(stmt_, index, value), "bind double");
    }

    void bindText(int index, const std::string& value) {
        check(sqlite3_bind_text(stmt_, index, value.c_str(), -1, SQLITE_TRANSIENT), "bind text");
    }

    void bindNull(int index) {
        check(sqlite3_bind_null(stmt_, index), "bind null");
    }

    bool stepRow() {
        const int code = sqlite3_step(stmt_);
        if (code == SQLITE_ROW) {
            return true;
        }
        if (code == SQLITE_DONE) {
            return false;
        }
        throw std::runtime_error("SQLite step failed: " + std::string(sqlite3_errmsg(db_)));
    }

    void exec() {
        if (stepRow()) {
            throw std::runtime_error("SQLite exec returned an unexpected row");
        }
    }

    int columnInt(int index) const {
        return sqlite3_column_int(stmt_, index);
    }

    std::int64_t columnInt64(int index) const {
        return static_cast<std::int64_t>(sqlite3_column_int64(stmt_, index));
    }

    double columnDouble(int index) const {
        return sqlite3_column_double(stmt_, index);
    }

    std::string columnText(int index) const {
        const unsigned char* text = sqlite3_column_text(stmt_, index);
        if (text == nullptr) {
            return {};
        }
        return std::string(reinterpret_cast<const char*>(text),
                           static_cast<std::size_t>(sqlite3_column_bytes(stmt_, index)));
    }

    bool columnIsNull(int index) const {
        return sqlite3_column_type(stmt_, index) == SQLITE_NULL;
    }

    void reset() {
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
    }

private:
    void check(int code, const char* action) {
        if (code != SQLITE_OK) {
            throw std::runtime_error(std::string("SQLite ") + action + " failed: " +
                                     sqlite3_errmsg(db_));
        }
    }

    sqlite3* db_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;
};

std::map<std::string, int> loadZoneCounts(sqlite3* db, std::int64_t observationId) {
    std::map<std::string, int> counts;
    Statement stmt(db,
                   "SELECT zone_name, count FROM zone_observations WHERE observation_id = ? "
                   "ORDER BY zone_name;");
    stmt.bindInt64(1, observationId);
    while (stmt.stepRow()) {
        counts[stmt.columnText(0)] = stmt.columnInt(1);
    }
    return counts;
}

FrameObservation readObservation(const Statement& stmt, sqlite3* db) {
    FrameObservation observation;
    observation.id = stmt.columnInt64(0);
    observation.batchId = stmt.columnInt(1);
    observation.detectorVersionId = stmt.columnInt(2);
    observation.imageName = stmt.columnText(3);
    observation.imagePath = stmt.columnText(4);
    observation.capturedAt = stmt.columnText(5);
    observation.capturedEpoch = static_cast<std::time_t>(stmt.columnInt64(6));
    observation.total = stmt.columnInt(7);
    observation.excluded = stmt.columnInt(8);
    observation.outside = stmt.columnInt(9);
    observation.meanConfidence = stmt.columnDouble(10);
    observation.lowConfidenceRatio = stmt.columnDouble(11);
    observation.qualityFlags = stmt.columnText(12);
    observation.imageSha256 = stmt.columnText(13);
    observation.processingMode = stmt.columnText(14);
    observation.zoneCounts = loadZoneCounts(db, observation.id);
    return observation;
}

const char* kObservationColumns =
    "o.id, o.batch_id, o.detector_version_id, o.image_name, o.image_path, "
    "o.captured_at, o.captured_epoch, o.total, o.excluded, o.outside, "
    "o.mean_confidence, o.low_confidence_ratio, o.quality_flags, "
    "o.image_sha256, o.processing_mode";

}  // namespace

Database::Database(const std::filesystem::path& path) : path_(path) {
    if (!path_.parent_path().empty()) {
        std::error_code error;
        std::filesystem::create_directories(path_.parent_path(), error);
    }
    const std::string utf8 = path_.u8string();
    const int code = sqlite3_open_v2(utf8.c_str(), &db_,
                                     SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                                     nullptr);
    if (code != SQLITE_OK) {
        const std::string message = db_ != nullptr ? sqlite3_errmsg(db_) : "unknown error";
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        throw std::runtime_error("Cannot open SQLite database '" + utf8 + "': " + message);
    }
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA foreign_keys = ON;");
    exec("PRAGMA journal_mode = WAL;");
    exec("PRAGMA synchronous = NORMAL;");
    createSchema();
}

Database::~Database() {
    if (db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

const std::filesystem::path& Database::path() const {
    return path_;
}

bool Database::isOpen() const {
    return db_ != nullptr;
}

sqlite3* Database::handleOrThrow() const {
    if (db_ == nullptr) {
        throw std::runtime_error("SQLite database is closed");
    }
    return db_;
}

void Database::exec(const std::string& sql) {
    char* message = nullptr;
    const int code = sqlite3_exec(handleOrThrow(), sql.c_str(), nullptr, nullptr, &message);
    if (code != SQLITE_OK) {
        std::string error = message != nullptr ? message : sqlite3_errmsg(db_);
        if (message != nullptr) {
            sqlite3_free(message);
        }
        throw std::runtime_error("SQLite exec failed: " + error);
    }
}

void Database::createSchema() {
    exec(R"SQL(
CREATE TABLE IF NOT EXISTS detector_versions (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL,
    path TEXT NOT NULL,
    sha256 TEXT NOT NULL UNIQUE,
    params_json TEXT NOT NULL DEFAULT '',
    quality_note TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS batches (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    started_at TEXT NOT NULL,
    finished_at TEXT NOT NULL DEFAULT '',
    source_dir TEXT NOT NULL,
    output_dir TEXT NOT NULL,
    detector_version_id INTEGER REFERENCES detector_versions(id),
    status TEXT NOT NULL,
    images_total INTEGER NOT NULL DEFAULT 0,
    images_processed INTEGER NOT NULL DEFAULT 0,
    images_skipped INTEGER NOT NULL DEFAULT 0,
    model_info TEXT NOT NULL DEFAULT '',
    note TEXT NOT NULL DEFAULT ''
);
CREATE TABLE IF NOT EXISTS observations (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    batch_id INTEGER REFERENCES batches(id),
    detector_version_id INTEGER NOT NULL REFERENCES detector_versions(id),
    image_name TEXT NOT NULL,
    image_path TEXT NOT NULL,
    captured_at TEXT NOT NULL,
    captured_epoch INTEGER NOT NULL,
    total INTEGER NOT NULL,
    excluded INTEGER NOT NULL DEFAULT 0,
    outside INTEGER NOT NULL DEFAULT 0,
    mean_confidence REAL NOT NULL DEFAULT 0,
    low_confidence_ratio REAL NOT NULL DEFAULT 0,
    quality_flags TEXT NOT NULL DEFAULT '',
    image_sha256 TEXT NOT NULL DEFAULT '',
    processing_mode TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL,
    UNIQUE(image_name, captured_epoch, detector_version_id)
);
CREATE INDEX IF NOT EXISTS idx_observations_time
    ON observations(captured_epoch);
CREATE INDEX IF NOT EXISTS idx_observations_version_time
    ON observations(detector_version_id, captured_epoch);
CREATE TABLE IF NOT EXISTS zone_observations (
    observation_id INTEGER NOT NULL REFERENCES observations(id) ON DELETE CASCADE,
    zone_name TEXT NOT NULL,
    count INTEGER NOT NULL,
    PRIMARY KEY (observation_id, zone_name)
);
CREATE TABLE IF NOT EXISTS forecast_runs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    created_at TEXT NOT NULL,
    mode TEXT NOT NULL,
    target_zone TEXT NOT NULL DEFAULT '',
    origin_at TEXT NOT NULL,
    target_at TEXT NOT NULL,
    horizon_hours REAL NOT NULL,
    method TEXT NOT NULL,
    value REAL NOT NULL,
    lower_bound REAL NOT NULL,
    upper_bound REAL NOT NULL,
    occupancy_percent REAL NOT NULL,
    reliability TEXT NOT NULL,
    status TEXT NOT NULL,
    details_json TEXT NOT NULL DEFAULT ''
);
CREATE INDEX IF NOT EXISTS idx_forecast_created
    ON forecast_runs(created_at);
CREATE TABLE IF NOT EXISTS settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
)SQL");

    // Migration for databases created before SHA-256 based reprocessing
    // protection was added. Existing rows keep empty values and will be
    // processed once, after which their hashes are stored.
    auto ensureColumn = [&](const std::string& table, const std::string& column,
                            const std::string& definition) {
        Statement info(handleOrThrow(), "PRAGMA table_info(" + table + ");");
        while (info.stepRow()) {
            if (info.columnText(1) == column) {
                return;
            }
        }
        exec("ALTER TABLE " + table + " ADD COLUMN " + column + " " + definition + ";");
    };
    ensureColumn("observations", "image_sha256", "TEXT NOT NULL DEFAULT ''");
    ensureColumn("observations", "processing_mode", "TEXT NOT NULL DEFAULT ''");

    exec("CREATE INDEX IF NOT EXISTS idx_observations_sha_version "
         "ON observations(image_sha256, detector_version_id);");
    exec("PRAGMA user_version = 2;");
}

int Database::upsertDetectorVersion(const DetectorVersion& version) {
    const std::string createdAt = version.createdAt.empty() ? formatIso(now()) : version.createdAt;
    Statement stmt(handleOrThrow(), R"SQL(
INSERT INTO detector_versions(name, path, sha256, params_json, quality_note, created_at)
VALUES (?, ?, ?, ?, ?, ?)
ON CONFLICT(sha256) DO UPDATE SET
    name = excluded.name,
    path = excluded.path,
    params_json = CASE WHEN excluded.params_json <> '' THEN excluded.params_json
                       ELSE detector_versions.params_json END,
    quality_note = CASE WHEN excluded.quality_note <> '' THEN excluded.quality_note
                        ELSE detector_versions.quality_note END;
)SQL");
    stmt.bindText(1, version.name);
    stmt.bindText(2, version.path);
    stmt.bindText(3, version.sha256);
    stmt.bindText(4, version.paramsJson);
    stmt.bindText(5, version.qualityNote);
    stmt.bindText(6, createdAt);
    stmt.exec();

    Statement select(handleOrThrow(), "SELECT id FROM detector_versions WHERE sha256 = ?;");
    select.bindText(1, version.sha256);
    if (!select.stepRow()) {
        throw std::runtime_error("Detector version was not stored");
    }
    return select.columnInt(0);
}

std::vector<DetectorVersion> Database::detectorVersions() const {
    std::vector<DetectorVersion> result;
    Statement stmt(handleOrThrow(),
                   "SELECT id, name, path, sha256, params_json, quality_note, created_at "
                   "FROM detector_versions ORDER BY id;");
    while (stmt.stepRow()) {
        DetectorVersion item;
        item.id = stmt.columnInt(0);
        item.name = stmt.columnText(1);
        item.path = stmt.columnText(2);
        item.sha256 = stmt.columnText(3);
        item.paramsJson = stmt.columnText(4);
        item.qualityNote = stmt.columnText(5);
        item.createdAt = stmt.columnText(6);
        result.push_back(std::move(item));
    }
    return result;
}

std::optional<DetectorVersion> Database::detectorVersion(int id) const {
    Statement stmt(handleOrThrow(),
                   "SELECT id, name, path, sha256, params_json, quality_note, created_at "
                   "FROM detector_versions WHERE id = ?;");
    stmt.bindInt(1, id);
    if (!stmt.stepRow()) {
        return std::nullopt;
    }
    DetectorVersion item;
    item.id = stmt.columnInt(0);
    item.name = stmt.columnText(1);
    item.path = stmt.columnText(2);
    item.sha256 = stmt.columnText(3);
    item.paramsJson = stmt.columnText(4);
    item.qualityNote = stmt.columnText(5);
    item.createdAt = stmt.columnText(6);
    return item;
}

std::optional<DetectorVersion> Database::detectorVersionBySha(const std::string& sha256) const {
    if (sha256.empty()) {
        return std::nullopt;
    }
    Statement stmt(handleOrThrow(),
                   "SELECT id, name, path, sha256, params_json, quality_note, created_at "
                   "FROM detector_versions WHERE sha256 = ?;");
    stmt.bindText(1, sha256);
    if (!stmt.stepRow()) {
        return std::nullopt;
    }
    DetectorVersion item;
    item.id = stmt.columnInt(0);
    item.name = stmt.columnText(1);
    item.path = stmt.columnText(2);
    item.sha256 = stmt.columnText(3);
    item.paramsJson = stmt.columnText(4);
    item.qualityNote = stmt.columnText(5);
    item.createdAt = stmt.columnText(6);
    return item;
}

int Database::beginBatch(const BatchRecord& batch) {
    Statement stmt(handleOrThrow(), R"SQL(
INSERT INTO batches(started_at, finished_at, source_dir, output_dir, detector_version_id,
                    status, images_total, images_processed, images_skipped, model_info, note)
VALUES (?, '', ?, ?, ?, ?, ?, ?, ?, ?, ?);
)SQL");
    stmt.bindText(1, batch.startedAt.empty() ? formatIso(now()) : batch.startedAt);
    stmt.bindText(2, batch.sourceDir);
    stmt.bindText(3, batch.outputDir);
    if (batch.detectorVersionId > 0) {
        stmt.bindInt(4, batch.detectorVersionId);
    } else {
        stmt.bindNull(4);
    }
    stmt.bindText(5, batch.status);
    stmt.bindInt(6, batch.imagesTotal);
    stmt.bindInt(7, batch.imagesProcessed);
    stmt.bindInt(8, batch.imagesSkipped);
    stmt.bindText(9, batch.modelInfo);
    stmt.bindText(10, batch.note);
    stmt.exec();
    return static_cast<int>(sqlite3_last_insert_rowid(handleOrThrow()));
}

void Database::finishBatch(int batchId, const std::string& status, int processed, int skipped,
                           const std::string& note) {
    Statement stmt(handleOrThrow(), R"SQL(
UPDATE batches
SET finished_at = ?, status = ?, images_processed = ?, images_skipped = ?,
    note = CASE WHEN ? <> '' THEN ? ELSE note END
WHERE id = ?;
)SQL");
    stmt.bindText(1, formatIso(now()));
    stmt.bindText(2, status);
    stmt.bindInt(3, processed);
    stmt.bindInt(4, skipped);
    stmt.bindText(5, note);
    stmt.bindText(6, note);
    stmt.bindInt(7, batchId);
    stmt.exec();
}

std::vector<BatchRecord> Database::batches(int limit) const {
    std::vector<BatchRecord> result;
    Statement stmt(handleOrThrow(), R"SQL(
SELECT id, started_at, finished_at, source_dir, output_dir, COALESCE(detector_version_id, 0),
       status, images_total, images_processed, images_skipped, model_info, note
FROM batches ORDER BY id DESC LIMIT ?;
)SQL");
    stmt.bindInt(1, std::max(1, limit));
    while (stmt.stepRow()) {
        BatchRecord item;
        item.id = stmt.columnInt(0);
        item.startedAt = stmt.columnText(1);
        item.finishedAt = stmt.columnText(2);
        item.sourceDir = stmt.columnText(3);
        item.outputDir = stmt.columnText(4);
        item.detectorVersionId = stmt.columnInt(5);
        item.status = stmt.columnText(6);
        item.imagesTotal = stmt.columnInt(7);
        item.imagesProcessed = stmt.columnInt(8);
        item.imagesSkipped = stmt.columnInt(9);
        item.modelInfo = stmt.columnText(10);
        item.note = stmt.columnText(11);
        result.push_back(std::move(item));
    }
    return result;
}

int64_t Database::upsertObservation(const FrameObservation& observation, int batchId,
                                    int detectorVersionId) {
    sqlite3* db = handleOrThrow();
    exec("SAVEPOINT upsert_observation;");
    try {
        Statement stmt(db, R"SQL(
INSERT INTO observations(batch_id, detector_version_id, image_name, image_path, captured_at,
                         captured_epoch, total, excluded, outside, mean_confidence,
                         low_confidence_ratio, quality_flags, image_sha256, processing_mode,
                         created_at)
VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
ON CONFLICT(image_name, captured_epoch, detector_version_id) DO UPDATE SET
    batch_id = excluded.batch_id,
    image_path = excluded.image_path,
    captured_at = excluded.captured_at,
    total = excluded.total,
    excluded = excluded.excluded,
    outside = excluded.outside,
    mean_confidence = excluded.mean_confidence,
    low_confidence_ratio = excluded.low_confidence_ratio,
    quality_flags = excluded.quality_flags,
    image_sha256 = excluded.image_sha256,
    processing_mode = excluded.processing_mode,
    created_at = excluded.created_at;
)SQL");
        stmt.bindInt(1, batchId);
        stmt.bindInt(2, detectorVersionId);
        stmt.bindText(3, observation.imageName);
        stmt.bindText(4, observation.imagePath);
        stmt.bindText(5, observation.capturedAt);
        stmt.bindInt64(6, static_cast<std::int64_t>(observation.capturedEpoch));
        stmt.bindInt(7, observation.total);
        stmt.bindInt(8, observation.excluded);
        stmt.bindInt(9, observation.outside);
        stmt.bindDouble(10, observation.meanConfidence);
        stmt.bindDouble(11, observation.lowConfidenceRatio);
        stmt.bindText(12, observation.qualityFlags);
        stmt.bindText(13, observation.imageSha256);
        stmt.bindText(14, observation.processingMode);
        stmt.bindText(15, formatIso(now()));
        stmt.exec();

        Statement select(db, R"SQL(
SELECT id FROM observations
WHERE image_name = ? AND captured_epoch = ? AND detector_version_id = ?;
)SQL");
        select.bindText(1, observation.imageName);
        select.bindInt64(2, static_cast<std::int64_t>(observation.capturedEpoch));
        select.bindInt(3, detectorVersionId);
        if (!select.stepRow()) {
            throw std::runtime_error("Observation was not stored");
        }
        const std::int64_t id = select.columnInt64(0);

        Statement clearZones(db, "DELETE FROM zone_observations WHERE observation_id = ?;");
        clearZones.bindInt64(1, id);
        clearZones.exec();

        Statement insertZone(db,
                             "INSERT INTO zone_observations(observation_id, zone_name, count) "
                             "VALUES (?, ?, ?);");
        for (const auto& [name, count] : observation.zoneCounts) {
            insertZone.reset();
            insertZone.bindInt64(1, id);
            insertZone.bindText(2, name);
            insertZone.bindInt(3, count);
            insertZone.exec();
        }
        exec("RELEASE SAVEPOINT upsert_observation;");
        return id;
    } catch (...) {
        try {
            exec("ROLLBACK TO SAVEPOINT upsert_observation;");
            exec("RELEASE SAVEPOINT upsert_observation;");
        } catch (...) {
        }
        throw;
    }
}

bool Database::observationExists(const std::string& imageName, std::time_t capturedEpoch,
                                 int versionId) const {
    Statement stmt(handleOrThrow(), R"SQL(
SELECT 1 FROM observations
WHERE image_name = ? AND captured_epoch = ? AND detector_version_id = ? LIMIT 1;
)SQL");
    stmt.bindText(1, imageName);
    stmt.bindInt64(2, static_cast<std::int64_t>(capturedEpoch));
    stmt.bindInt(3, versionId);
    return stmt.stepRow();
}

std::vector<std::string> Database::processedImageHashes(int versionId) const {
    std::vector<std::string> result;
    const std::string sql = versionId > 0
        ? "SELECT DISTINCT image_sha256 FROM observations WHERE detector_version_id = ? "
          "AND image_sha256 <> '' ORDER BY image_sha256;"
        : "SELECT DISTINCT image_sha256 FROM observations WHERE image_sha256 <> '' "
          "ORDER BY image_sha256;";
    Statement stmt(handleOrThrow(), sql);
    if (versionId > 0) stmt.bindInt(1, versionId);
    while (stmt.stepRow()) {
        result.push_back(stmt.columnText(0));
    }
    return result;
}

std::vector<FrameObservation> Database::observations(std::time_t fromEpoch, std::time_t toEpoch,
                                                     int versionId, int limit,
                                                     bool ascending) const {
    std::vector<FrameObservation> result;
    sqlite3* db = handleOrThrow();
    std::ostringstream sql;
    sql << "SELECT " << kObservationColumns << " FROM observations o WHERE 1=1";
    if (fromEpoch > 0) {
        sql << " AND o.captured_epoch >= ?";
    }
    if (toEpoch > 0) {
        sql << " AND o.captured_epoch <= ?";
    }
    if (versionId > 0) {
        sql << " AND o.detector_version_id = ?";
    }
    sql << " ORDER BY o.captured_epoch " << (ascending ? "ASC" : "DESC") << ", o.id ASC";
    if (limit > 0) {
        sql << " LIMIT ?";
    }
    sql << ";";

    Statement stmt(db, sql.str());
    int index = 1;
    if (fromEpoch > 0) {
        stmt.bindInt64(index++, static_cast<std::int64_t>(fromEpoch));
    }
    if (toEpoch > 0) {
        stmt.bindInt64(index++, static_cast<std::int64_t>(toEpoch));
    }
    if (versionId > 0) {
        stmt.bindInt(index++, versionId);
    }
    if (limit > 0) {
        stmt.bindInt(index++, limit);
    }
    while (stmt.stepRow()) {
        result.push_back(readObservation(stmt, db));
    }
    return result;
}

std::vector<FrameObservation> Database::observationsForVersion(int versionId) const {
    return observations(0, 0, versionId, 0, true);
}

CoverageDay Database::coverageDay(std::time_t day, int versionId, int binMinutes) const {
    if (binMinutes <= 0 || 1440 % binMinutes != 0) {
        throw std::invalid_argument("Coverage bin size must divide 1440 minutes");
    }
    CoverageDay result;
    result.dayStart = dayStart(day);
    const int bins = 1440 / binMinutes;
    result.observationsPerBin.assign(static_cast<std::size_t>(bins), 0);
    result.vehiclesPerBin.assign(static_cast<std::size_t>(bins), 0);
    const auto rows = observations(result.dayStart, addDays(result.dayStart, 1), versionId, 0, true);
    for (const auto& row : rows) {
        if (row.capturedEpoch < result.dayStart || row.capturedEpoch >= addDays(result.dayStart, 1)) {
            continue;
        }
        if (row.qualityFlags.find("capture_time_from_") != std::string::npos) {
            ++result.observations;
            ++result.untrustedTimestampObservations;
            continue;
        }
        const int minute = minuteOfDay(row.capturedEpoch);
        const int index = minute / binMinutes;
        if (index < 0 || index >= bins) {
            continue;
        }
        ++result.observations;
        if (row.total == 0) {
            ++result.zeroVehicleObservations;
        }
        ++result.observationsPerBin[static_cast<std::size_t>(index)];
        result.vehiclesPerBin[static_cast<std::size_t>(index)] += row.total;
        if (result.firstMinute < 0 || minute < result.firstMinute) result.firstMinute = minute;
        if (minute > result.lastMinute) result.lastMinute = minute;
    }
    for (int i = 0; i < bins; ++i) {
        if (result.observationsPerBin[static_cast<std::size_t>(i)] > 0) ++result.observedBins;
    }
    int i = 0;
    while (i < bins) {
        if (result.observationsPerBin[static_cast<std::size_t>(i)] > 0) {
            ++i;
            continue;
        }
        const int begin = i;
        while (i < bins && result.observationsPerBin[static_cast<std::size_t>(i)] == 0) ++i;
        const int startMinute = begin * binMinutes;
        const int endMinute = i * binMinutes;
        auto clock = [](int minute) {
            std::ostringstream out;
            out << (minute / 60 < 10 ? "0" : "") << minute / 60 << ':'
                << (minute % 60 < 10 ? "0" : "") << minute % 60;
            return out.str();
        };
        result.missingRanges.push_back(clock(startMinute) + "–" + (endMinute == 1440 ? "24:00" : clock(endMinute)));
    }
    return result;
}

std::vector<std::time_t> Database::observationDays(int versionId, std::time_t fromEpoch,
                                                   std::time_t toEpoch) const {
    std::vector<std::time_t> days;
    const auto rows = observations(fromEpoch, toEpoch, versionId, 0, true);
    for (const auto& row : rows) {
        const auto day = dayStart(row.capturedEpoch);
        if (days.empty() || days.back() != day) days.push_back(day);
    }
    return days;
}

std::vector<int> Database::detectorVersionsForDay(std::time_t day) const {
    std::vector<int> result;
    const auto begin = dayStart(day);
    const auto end = addDays(begin, 1);
    Statement stmt(handleOrThrow(),
                   "SELECT DISTINCT detector_version_id FROM observations "
                   "WHERE captured_epoch >= ? AND captured_epoch < ? "
                   "ORDER BY detector_version_id;");
    stmt.bindInt64(1, static_cast<std::int64_t>(begin));
    stmt.bindInt64(2, static_cast<std::int64_t>(end));
    while (stmt.stepRow()) result.push_back(stmt.columnInt(0));
    return result;
}

void Database::replaceObservationRange(std::time_t fromEpoch, std::time_t toEpoch, int versionId,
                                       int batchId,
                                       const std::vector<FrameObservation>& rows) {
    if (versionId <= 0 || fromEpoch <= 0 || toEpoch <= fromEpoch) {
        throw std::invalid_argument("Invalid version or observation replacement range");
    }
    exec("SAVEPOINT replace_observation_range;");
    try {
        Statement remove(handleOrThrow(),
                         "DELETE FROM observations WHERE detector_version_id = ? "
                         "AND captured_epoch >= ? AND captured_epoch < ?;");
        remove.bindInt(1, versionId);
        remove.bindInt64(2, static_cast<std::int64_t>(fromEpoch));
        remove.bindInt64(3, static_cast<std::int64_t>(toEpoch));
        remove.exec();
        for (const auto& row : rows) {
            if (row.capturedEpoch < fromEpoch || row.capturedEpoch >= toEpoch) {
                throw std::runtime_error("Replacement observation is outside the selected range");
            }
            upsertObservation(row, batchId, versionId);
        }
        exec("RELEASE SAVEPOINT replace_observation_range;");
    } catch (...) {
        try {
            exec("ROLLBACK TO SAVEPOINT replace_observation_range;");
            exec("RELEASE SAVEPOINT replace_observation_range;");
        } catch (...) {
        }
        throw;
    }
}

std::optional<FrameObservation> Database::latestObservation(int versionId) const {
    sqlite3* db = handleOrThrow();
    std::ostringstream sql;
    sql << "SELECT " << kObservationColumns << " FROM observations o";
    if (versionId > 0) {
        sql << " WHERE o.detector_version_id = ?";
    }
    sql << " ORDER BY o.captured_epoch DESC, o.id DESC LIMIT 1;";
    Statement stmt(db, sql.str());
    if (versionId > 0) {
        stmt.bindInt(1, versionId);
    }
    if (!stmt.stepRow()) {
        return std::nullopt;
    }
    return readObservation(stmt, db);
}

int Database::activeDetectorVersion() {
    const std::string stored = setting("active_detector_version");
    if (!stored.empty()) {
        try {
            const int id = std::stoi(stored);
            if (detectorVersion(id).has_value()) {
                return id;
            }
        } catch (const std::exception&) {
        }
    }
    Statement stmt(handleOrThrow(), R"SQL(
SELECT detector_version_id FROM observations
GROUP BY detector_version_id
ORDER BY COUNT(*) DESC, MAX(captured_epoch) DESC
LIMIT 1;
)SQL");
    int id = 0;
    if (stmt.stepRow()) {
        id = stmt.columnInt(0);
    }
    if (id > 0) {
        setSetting("active_detector_version", std::to_string(id));
    }
    return id;
}

void Database::setActiveDetectorVersion(int versionId) {
    if (versionId <= 0 || !detectorVersion(versionId).has_value()) {
        throw std::runtime_error("Unknown detector version id");
    }
    setSetting("active_detector_version", std::to_string(versionId));
}

std::string Database::setting(const std::string& key, const std::string& fallback) const {
    Statement stmt(handleOrThrow(), "SELECT value FROM settings WHERE key = ?;");
    stmt.bindText(1, key);
    if (!stmt.stepRow()) {
        return fallback;
    }
    return stmt.columnText(0);
}

void Database::setSetting(const std::string& key, const std::string& value) {
    Statement stmt(handleOrThrow(), R"SQL(
INSERT INTO settings(key, value) VALUES (?, ?)
ON CONFLICT(key) DO UPDATE SET value = excluded.value;
)SQL");
    stmt.bindText(1, key);
    stmt.bindText(2, value);
    stmt.exec();
}

DatabaseStats Database::stats() {
    DatabaseStats result;
    sqlite3* db = handleOrThrow();
    result.activeVersionId = activeDetectorVersion();

    {
        Statement stmt(db, "SELECT COUNT(*), COUNT(DISTINCT image_name || '|' || captured_epoch) "
                           "FROM observations;");
        if (stmt.stepRow()) {
            result.observations = stmt.columnInt64(0);
            result.zones = stmt.columnInt64(1);
        }
    }
    {
        Statement stmt(db, "SELECT COUNT(*) FROM detector_versions;");
        if (stmt.stepRow()) {
            result.detectorVersions = stmt.columnInt(0);
        }
    }
    {
        Statement stmt(db, "SELECT COUNT(*) FROM batches;");
        if (stmt.stepRow()) {
            result.batches = stmt.columnInt(0);
        }
    }
    {
        Statement stmt(db, "SELECT MIN(captured_epoch), MAX(captured_epoch) FROM observations "
                           "WHERE detector_version_id = ?;");
        stmt.bindInt(1, result.activeVersionId);
        if (stmt.stepRow() && !stmt.columnIsNull(0) && !stmt.columnIsNull(1)) {
            result.firstEpoch = static_cast<std::time_t>(stmt.columnInt64(0));
            result.lastEpoch = static_cast<std::time_t>(stmt.columnInt64(1));
        }
    }
    std::error_code error;
    result.fileBytes = std::filesystem::file_size(path_, error);
    if (error) {
        result.fileBytes = 0;
    }
    std::string report;
    result.integrityOk = checkIntegrity(report);
    result.integrityReport = report;
    return result;
}

ModelComparison Database::compareDetectorVersions(int versionA, int versionB) const {
    ModelComparison result;
    result.versionA = versionA;
    result.versionB = versionB;
    sqlite3* db = handleOrThrow();

    auto countVersion = [&](int versionId) {
        Statement stmt(db, "SELECT COUNT(*) FROM observations WHERE detector_version_id = ?;");
        stmt.bindInt(1, versionId);
        return stmt.stepRow() ? stmt.columnInt(0) : 0;
    };
    result.framesA = countVersion(versionA);
    result.framesB = countVersion(versionB);

    {
        Statement stmt(db, R"SQL(
SELECT COUNT(*), AVG(a.total), AVG(b.total), AVG(ABS(a.total - b.total)),
       AVG(a.total - b.total)
FROM observations a
JOIN observations b
  ON a.image_name = b.image_name AND a.captured_epoch = b.captured_epoch
WHERE a.detector_version_id = ? AND b.detector_version_id = ?;
)SQL");
        stmt.bindInt(1, versionA);
        stmt.bindInt(2, versionB);
        if (stmt.stepRow() && !stmt.columnIsNull(0)) {
            result.commonFrames = stmt.columnInt(0);
            result.meanTotalA = stmt.columnDouble(1);
            result.meanTotalB = stmt.columnDouble(2);
            result.meanAbsDiff = stmt.columnDouble(3);
            result.meanSignedDiff = stmt.columnDouble(4);
        }
    }

    {
        Statement stmt(db, R"SQL(
SELECT za.zone_name, AVG(ABS(za.count - zb.count))
FROM zone_observations za
JOIN zone_observations zb
  ON zb.observation_id = (SELECT ob.id FROM observations ob
                          WHERE ob.detector_version_id = ?
                            AND ob.image_name = (SELECT oa.image_name FROM observations oa WHERE oa.id = za.observation_id)
                            AND ob.captured_epoch = (SELECT oa.captured_epoch FROM observations oa WHERE oa.id = za.observation_id))
 AND zb.zone_name = za.zone_name
JOIN observations oa ON oa.id = za.observation_id AND oa.detector_version_id = ?
GROUP BY za.zone_name ORDER BY za.zone_name;
)SQL");
        stmt.bindInt(1, versionB);
        stmt.bindInt(2, versionA);
        while (stmt.stepRow()) {
            result.zoneMeanAbsDiff[stmt.columnText(0)] = stmt.columnDouble(1);
        }
    }
    return result;
}

bool Database::checkIntegrity(std::string& report) {
    try {
        Statement stmt(handleOrThrow(), "PRAGMA quick_check;");
        report.clear();
        bool ok = true;
        while (stmt.stepRow()) {
            const std::string line = stmt.columnText(0);
            if (!report.empty()) {
                report += "; ";
            }
            report += line;
            if (line != "ok") {
                ok = false;
            }
        }
        if (report.empty()) {
            report = "no result";
            ok = false;
        }
        return ok;
    } catch (const std::exception& error) {
        report = error.what();
        return false;
    }
}

int Database::saveForecast(const StoredForecast& forecast) {
    Statement stmt(handleOrThrow(), R"SQL(
INSERT INTO forecast_runs(created_at, mode, target_zone, origin_at, target_at, horizon_hours,
                          method, value, lower_bound, upper_bound, occupancy_percent,
                          reliability, status, details_json)
VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
)SQL");
    stmt.bindText(1, forecast.createdAt.empty() ? formatIso(now()) : forecast.createdAt);
    stmt.bindText(2, forecast.mode);
    stmt.bindText(3, forecast.targetZone);
    stmt.bindText(4, forecast.originAt);
    stmt.bindText(5, forecast.targetAt);
    stmt.bindDouble(6, forecast.horizonHours);
    stmt.bindText(7, forecast.method);
    stmt.bindDouble(8, forecast.value);
    stmt.bindDouble(9, forecast.lowerBound);
    stmt.bindDouble(10, forecast.upperBound);
    stmt.bindDouble(11, forecast.occupancyPercent);
    stmt.bindText(12, forecast.reliability);
    stmt.bindText(13, forecast.status);
    stmt.bindText(14, forecast.detailsJson);
    stmt.exec();
    return static_cast<int>(sqlite3_last_insert_rowid(handleOrThrow()));
}

std::vector<StoredForecast> Database::recentForecasts(int limit) const {
    std::vector<StoredForecast> result;
    Statement stmt(handleOrThrow(), R"SQL(
SELECT id, created_at, mode, target_zone, origin_at, target_at, horizon_hours, method,
       value, lower_bound, upper_bound, occupancy_percent, reliability, status, details_json
FROM forecast_runs ORDER BY id DESC LIMIT ?;
)SQL");
    stmt.bindInt(1, std::max(1, limit));
    while (stmt.stepRow()) {
        StoredForecast item;
        item.id = stmt.columnInt(0);
        item.createdAt = stmt.columnText(1);
        item.mode = stmt.columnText(2);
        item.targetZone = stmt.columnText(3);
        item.originAt = stmt.columnText(4);
        item.targetAt = stmt.columnText(5);
        item.horizonHours = stmt.columnDouble(6);
        item.method = stmt.columnText(7);
        item.value = stmt.columnDouble(8);
        item.lowerBound = stmt.columnDouble(9);
        item.upperBound = stmt.columnDouble(10);
        item.occupancyPercent = stmt.columnDouble(11);
        item.reliability = stmt.columnText(12);
        item.status = stmt.columnText(13);
        item.detailsJson = stmt.columnText(14);
        result.push_back(std::move(item));
    }
    return result;
}

}  // namespace parking
