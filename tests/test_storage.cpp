#include "parking/AppSettings.hpp"
#include "parking/Database.hpp"
#include "parking/HistoryImport.hpp"
#include "parking/Sha256.hpp"
#include "parking/TimeUtils.hpp"

#include <gtest/gtest.h>
#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

std::filesystem::path uniqueTempDir(const std::string& name) {
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() /
                     ("parking_tests_" + name + "_" + std::to_string(stamp));
    std::filesystem::create_directories(dir);
    return dir;
}

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name) : path(uniqueTempDir(name)) {}
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

parking::FrameObservation makeObservation(const std::string& name, std::time_t epoch, int total,
                                          int zone1, int zone2) {
    parking::FrameObservation observation;
    observation.imageName = name;
    observation.imagePath = name;
    observation.capturedEpoch = epoch;
    observation.capturedAt = parking::formatIso(epoch);
    observation.total = total;
    observation.zoneCounts = {{"zone_1", zone1}, {"zone_2", zone2}};
    observation.meanConfidence = 0.8;
    return observation;
}

}  // namespace

TEST(Database, DetectorVersionUpsertBySha) {
    TempDir temp("versions");
    parking::Database db(temp.path / "parking.db");

    parking::DetectorVersion version;
    version.name = "model-A";
    version.path = "models/a.onnx";
    version.sha256 = parking::sha256Bytes("model-a-bytes");
    version.paramsJson = "{\"confidence\":0.5}";
    version.qualityNote = "note";

    const int first = db.upsertDetectorVersion(version);
    EXPECT_GT(first, 0);
    EXPECT_EQ(db.upsertDetectorVersion(version), first);
    EXPECT_EQ(db.detectorVersions().size(), 1u);

    version.name = "model-A renamed";
    EXPECT_EQ(db.upsertDetectorVersion(version), first);
    const auto stored = db.detectorVersion(first);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->name, "model-A renamed");
    EXPECT_EQ(db.detectorVersions().size(), 1u);
}

TEST(Database, ObservationUpsertIsIdempotentAndVersioned) {
    TempDir temp("observations");
    parking::Database db(temp.path / "parking.db");

    parking::DetectorVersion version;
    version.name = "v1";
    version.path = "v1.onnx";
    version.sha256 = parking::sha256Bytes("v1");
    const int v1 = db.upsertDetectorVersion(version);

    parking::BatchRecord batch;
    batch.sourceDir = "input";
    batch.outputDir = "output";
    batch.detectorVersionId = v1;
    batch.imagesTotal = 1;
    const int batchId = db.beginBatch(batch);

    const std::time_t t = parking::makeLocalTime(2026, 11, 16, 10, 0, 0);
    const auto observation = makeObservation("frame1.jpg", t, 10, 8, 2);
    const int64_t id1 = db.upsertObservation(observation, batchId, v1);
    EXPECT_TRUE(db.observationExists("frame1.jpg", t, v1));

    auto changed = observation;
    changed.total = 12;
    changed.zoneCounts = {{"zone_1", 9}, {"zone_2", 3}};
    const int64_t id2 = db.upsertObservation(changed, batchId, v1);
    EXPECT_EQ(id1, id2);

    const auto rows = db.observationsForVersion(v1);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].total, 12);
    EXPECT_EQ(rows[0].zoneCounts.at("zone_1"), 9);
    EXPECT_EQ(rows[0].zoneCounts.at("zone_2"), 3);

    parking::DetectorVersion version2;
    version2.name = "v2";
    version2.path = "v2.onnx";
    version2.sha256 = parking::sha256Bytes("v2");
    const int v2 = db.upsertDetectorVersion(version2);
    db.upsertObservation(makeObservation("frame1.jpg", t, 11, 9, 2), batchId, v2);
    EXPECT_EQ(db.observationsForVersion(v1).size(), 1u);
    EXPECT_EQ(db.observationsForVersion(v2).size(), 1u);

    const auto comparison = db.compareDetectorVersions(v1, v2);
    EXPECT_EQ(comparison.commonFrames, 1);
    EXPECT_DOUBLE_EQ(comparison.meanAbsDiff, 1.0);
    EXPECT_DOUBLE_EQ(comparison.meanSignedDiff, 1.0);

    db.finishBatch(batchId, "completed", 1, 0, "done");
    const auto batches = db.batches();
    ASSERT_EQ(batches.size(), 1u);
    EXPECT_EQ(batches[0].status, "completed");
    EXPECT_EQ(batches[0].imagesProcessed, 1);

    db.setActiveDetectorVersion(v2);
    EXPECT_EQ(db.activeDetectorVersion(), v2);
    const auto stats = db.stats();
    EXPECT_EQ(stats.detectorVersions, 2);
    EXPECT_EQ(stats.batches, 1);
    EXPECT_EQ(stats.observations, 2);
    std::string report;
    EXPECT_TRUE(db.checkIntegrity(report));
    EXPECT_EQ(report, "ok");
}

TEST(Database, ProcessedHashesAreScopedByDetectorVersionAndMode) {
    TempDir temp("hashes");
    parking::Database db(temp.path / "parking.db");

    parking::DetectorVersion version1;
    version1.name = "v1";
    version1.path = "v1.onnx";
    version1.sha256 = parking::sha256Bytes("v1");
    version1.paramsJson = "{\"mode\":\"whole\"}";
    const int v1 = db.upsertDetectorVersion(version1);

    parking::DetectorVersion version2 = version1;
    version2.name = "v2";
    version2.sha256 = parking::sha256Bytes("v2");
    version2.paramsJson = "{\"mode\":\"tiling\"}";
    const int v2 = db.upsertDetectorVersion(version2);

    parking::BatchRecord batch;
    batch.sourceDir = "input";
    batch.outputDir = "output";
    batch.detectorVersionId = v1;
    const int batchId = db.beginBatch(batch);

    const std::time_t t = parking::makeLocalTime(2026, 11, 16, 10, 0, 0);
    auto observationA = makeObservation("a.jpg", t, 5, 4, 1);
    observationA.imageSha256 = "HASH_A";
    observationA.processingMode = "whole";
    db.upsertObservation(observationA, batchId, v1);

    auto observationB = makeObservation("b.jpg", t, 6, 5, 1);
    observationB.imageSha256 = "HASH_B";
    observationB.processingMode = "whole";
    db.upsertObservation(observationB, batchId, v1);

    // An old row without a hash must not be returned by the skip registry.
    db.upsertObservation(makeObservation("legacy.jpg", t, 7, 6, 1), batchId, v1);

    auto observationV2 = makeObservation("renamed_a.jpg", t, 5, 4, 1);
    observationV2.imageSha256 = "HASH_A";
    observationV2.processingMode = "tiling";
    db.upsertObservation(observationV2, batchId, v2);

    const auto hashesV1 = db.processedImageHashes(v1);
    ASSERT_EQ(hashesV1.size(), 2u);
    EXPECT_NE(std::find(hashesV1.begin(), hashesV1.end(), "HASH_A"), hashesV1.end());
    EXPECT_NE(std::find(hashesV1.begin(), hashesV1.end(), "HASH_B"), hashesV1.end());

    const auto hashesV2 = db.processedImageHashes(v2);
    ASSERT_EQ(hashesV2.size(), 1u);
    EXPECT_EQ(hashesV2[0], "HASH_A");
    const auto allHashes = db.processedImageHashes(0);
    EXPECT_EQ(allHashes.size(), 2u);
    EXPECT_NE(std::find(allHashes.begin(), allHashes.end(), "HASH_A"), allHashes.end());
    EXPECT_NE(std::find(allHashes.begin(), allHashes.end(), "HASH_B"), allHashes.end());

    const auto storedVersion = db.detectorVersionBySha(version2.sha256);
    ASSERT_TRUE(storedVersion.has_value());
    EXPECT_EQ(storedVersion->id, v2);
    EXPECT_FALSE(db.detectorVersionBySha("missing").has_value());

    const auto rows = db.observationsForVersion(v1);
    ASSERT_EQ(rows.size(), 3u);
    EXPECT_EQ(rows[0].imageSha256, "HASH_A");
    EXPECT_EQ(rows[0].processingMode, "whole");
}

TEST(Database, CoverageDistinguishesMissingBinsFromZeroVehicleObservations) {
    TempDir temp("coverage");
    parking::Database db(temp.path / "parking.db");
    parking::DetectorVersion version;
    version.name = "coverage";
    version.path = "coverage.onnx";
    version.sha256 = parking::sha256Bytes("coverage-model");
    const int versionId = db.upsertDetectorVersion(version);
    parking::BatchRecord batch;
    batch.sourceDir = "input";
    batch.outputDir = "output";
    batch.detectorVersionId = versionId;
    const int batchId = db.beginBatch(batch);
    const auto day = parking::makeLocalTime(2026, 11, 20, 0, 0, 0);
    auto first = makeObservation("first.jpg", day + 5 * 3600, 0, 0, 0);
    auto second = makeObservation("second.jpg", day + 6 * 3600, 7, 6, 1);
    auto last = makeObservation("last.jpg", day + 22 * 3600, 3, 3, 0);
    db.upsertObservation(first, batchId, versionId);
    db.upsertObservation(second, batchId, versionId);
    db.upsertObservation(last, batchId, versionId);

    const auto coverage = db.coverageDay(day, versionId);
    EXPECT_EQ(coverage.observations, 3);
    EXPECT_EQ(coverage.observedBins, 3);
    EXPECT_EQ(coverage.zeroVehicleObservations, 1);
    EXPECT_EQ(coverage.firstMinute, 300);
    EXPECT_EQ(coverage.lastMinute, 1320);
    EXPECT_EQ(coverage.observationsPerBin[30], 1);
    EXPECT_EQ(coverage.vehiclesPerBin[30], 0);
    EXPECT_EQ(coverage.observationsPerBin[36], 1);
    EXPECT_EQ(coverage.observationsPerBin[132], 1);
    EXPECT_EQ(coverage.missingRanges.front(), "00:00–05:00");
    EXPECT_EQ(coverage.missingRanges.back(), "22:10–24:00");
    const auto days = db.observationDays(versionId, day, day + 86400);
    ASSERT_EQ(days.size(), 1u);
    EXPECT_EQ(days.front(), day);
}

TEST(Database, ReplaceRangeIsVersionScopedAndRollsBackOnInvalidInput) {
    TempDir temp("replace_range");
    parking::Database db(temp.path / "parking.db");
    parking::DetectorVersion v1;
    v1.name = "v1"; v1.path = "v1.onnx"; v1.sha256 = parking::sha256Bytes("replace-v1");
    parking::DetectorVersion v2;
    v2.name = "v2"; v2.path = "v2.onnx"; v2.sha256 = parking::sha256Bytes("replace-v2");
    const int id1 = db.upsertDetectorVersion(v1);
    const int id2 = db.upsertDetectorVersion(v2);
    parking::BatchRecord batch;
    batch.sourceDir = "input"; batch.outputDir = "output"; batch.detectorVersionId = id1;
    const int batchId = db.beginBatch(batch);
    const auto day = parking::makeLocalTime(2026, 11, 20, 0, 0, 0);
    db.upsertObservation(makeObservation("old-v1.jpg", day + 3600, 10, 8, 2), batchId, id1);
    db.upsertObservation(makeObservation("old-v2.jpg", day + 3600, 20, 18, 2), batchId, id2);
    const auto replacement = makeObservation("new-v1.jpg", day + 7200, 13, 11, 2);
    db.replaceObservationRange(day, day + 86400, id1, batchId, {replacement});
    auto rows = db.observationsForVersion(id1);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows.front().imageName, "new-v1.jpg");
    EXPECT_EQ(db.observationsForVersion(id2).front().imageName, "old-v2.jpg");

    auto invalid = makeObservation("outside.jpg", day + 90000, 1, 1, 0);
    EXPECT_THROW(db.replaceObservationRange(day, day + 86400, id1, batchId, {invalid}),
                 std::runtime_error);
    rows = db.observationsForVersion(id1);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows.front().imageName, "new-v1.jpg");
}

TEST(Database, MigratesOldObservationsTableWithHashColumns) {
    TempDir temp("migration");
    const std::filesystem::path dbPath = temp.path / "parking.db";
    {
        sqlite3* raw = nullptr;
        ASSERT_EQ(sqlite3_open(dbPath.u8string().c_str(), &raw), SQLITE_OK);
        const char* oldSchema = R"SQL(
CREATE TABLE detector_versions (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL,
    path TEXT NOT NULL,
    sha256 TEXT NOT NULL UNIQUE,
    params_json TEXT NOT NULL DEFAULT '',
    quality_note TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL
);
CREATE TABLE observations (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    batch_id INTEGER,
    detector_version_id INTEGER NOT NULL,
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
    created_at TEXT NOT NULL,
    UNIQUE(image_name, captured_epoch, detector_version_id)
);
INSERT INTO detector_versions(id, name, path, sha256, params_json, quality_note, created_at)
VALUES (1, 'old', 'old.onnx', 'old-sha', '', '', '2026-01-01 00:00:00');
INSERT INTO observations(batch_id, detector_version_id, image_name, image_path, captured_at,
                         captured_epoch, total, excluded, outside, mean_confidence,
                         low_confidence_ratio, quality_flags, created_at)
VALUES (NULL, 1, 'old.jpg', 'old.jpg', '2026-11-16 10:00:00', 1792130400, 5, 0, 0, 0.8, 0,
        '', '2026-01-01 00:00:00');
)SQL";
        char* error = nullptr;
        const int code = sqlite3_exec(raw, oldSchema, nullptr, nullptr, &error);
        const std::string message = error != nullptr ? error : "";
        if (error != nullptr) {
            sqlite3_free(error);
        }
        ASSERT_EQ(code, SQLITE_OK) << message;
        sqlite3_close(raw);
    }

    parking::Database db(dbPath);
    const auto before = db.observationsForVersion(1);
    ASSERT_EQ(before.size(), 1u);
    EXPECT_TRUE(before[0].imageSha256.empty());
    EXPECT_TRUE(before[0].processingMode.empty());
    EXPECT_TRUE(db.processedImageHashes(1).empty());

    parking::BatchRecord batch;
    batch.sourceDir = "old";
    batch.outputDir = "old";
    batch.detectorVersionId = 1;
    const int batchId = db.beginBatch(batch);

    auto observation = before[0];
    observation.imageSha256 = "MIGRATED_HASH";
    observation.processingMode = "whole";
    db.upsertObservation(observation, batchId, 1);
    const auto hashes = db.processedImageHashes(1);
    ASSERT_EQ(hashes.size(), 1u);
    EXPECT_EQ(hashes[0], "MIGRATED_HASH");
    EXPECT_EQ(db.observationsForVersion(1)[0].processingMode, "whole");
}

TEST(Database, ImportOccupancyCsvIsIdempotent) {
    TempDir temp("import");
    const auto csvPath = temp.path / "occupancy.csv";
    {
        std::ofstream out(csvPath, std::ios::binary);
        out << "timestamp,filename,total,excluded,outside,zone_1,zone_2\n";
        out << "20261116_050250,2026-11-16_001_05_02_50.jpg,10,0,1,8,2\n";
        out << "20261116_050300,2026-11-16_001_05_03_00.jpg,12,0,0,9,3\n";
        out << "20261116_050310,2026-11-16_001_05_03_10.jpg,14,1,0,10,4\n";
        out << "broken,not-a-timestamp.jpg,1,0,0,1,0\n";
    }

    parking::AppSettings settings;
    settings.capacity.zones = {{"zone_1", 94.0}, {"zone_2", 18.0}};
    settings.quality.detectorNote = "test note";

    parking::Database db(temp.path / "parking.db");
    parking::ImportOptions options;
    options.csvPath = csvPath;
    options.label = "CSV test";
    options.makeActive = true;

    const auto first = parking::importOccupancyCsv(db, settings, options);
    ASSERT_TRUE(first.ok) << first.error;
    EXPECT_EQ(first.detectorVersionId, 1);
    EXPECT_EQ(first.framesImported, 3);
    EXPECT_EQ(first.skipped, 1);
    EXPECT_EQ(first.duplicatesUpdated, 0);
    EXPECT_EQ(db.activeDetectorVersion(), first.detectorVersionId);
    EXPECT_EQ(db.observationsForVersion(first.detectorVersionId).size(), 3u);

    const auto second = parking::importOccupancyCsv(db, settings, options);
    ASSERT_TRUE(second.ok) << second.error;
    EXPECT_EQ(second.batchId > first.batchId, true);
    EXPECT_EQ(second.framesImported, 3);
    EXPECT_EQ(second.duplicatesUpdated, 3);
    EXPECT_EQ(db.observations(0, 0, 0, 0, true).size(), 3u);
    EXPECT_EQ(db.detectorVersions().size(), 1u);

    const auto rows = db.observationsForVersion(first.detectorVersionId);
    ASSERT_EQ(rows.size(), 3u);
    EXPECT_EQ(parking::formatIso(rows[0].capturedEpoch), "2026-11-16 05:02:50");
    EXPECT_EQ(rows[0].total, 10);
    EXPECT_EQ(rows[0].zoneCounts.at("zone_1"), 8);
    EXPECT_EQ(rows[0].zoneCounts.at("zone_2"), 2);
    EXPECT_NE(rows[0].qualityFlags.find("imported_csv"), std::string::npos);

    const auto latest = db.latestObservation(first.detectorVersionId);
    ASSERT_TRUE(latest.has_value());
    EXPECT_EQ(latest->total, 14);
    EXPECT_EQ(latest->excluded, 1);
}

TEST(Sha256, MatchesKnownVector) {
    EXPECT_EQ(parking::sha256Bytes("abc"),
              "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
}

TEST(Sha256, DetectorVersionFingerprintDependsOnParams) {
    const std::string model = parking::sha256Bytes("model-bytes");
    const std::string fingerprintA = parking::detectorVersionSha(model, "{\"confidence\":0.3}");
    const std::string fingerprintB = parking::detectorVersionSha(model, "{\"confidence\":0.5}");
    EXPECT_EQ(fingerprintA, parking::detectorVersionSha(model, "{\"confidence\":0.3}"));
    EXPECT_NE(fingerprintA, fingerprintB);
    EXPECT_NE(fingerprintA, model);
}
