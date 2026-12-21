#include "parking/AppSettings.hpp"
#include "parking/Database.hpp"
#include "parking/HistoryImport.hpp"
#include "parking/Sha256.hpp"
#include "parking/TimeUtils.hpp"

#include <gtest/gtest.h>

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
