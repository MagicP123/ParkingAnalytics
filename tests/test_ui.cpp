// Smoke test of the Qt Widgets interface on a temporary, self-contained history:
// all four tabs are constructed, history statistics and period comparison are
// rebuilt, the active detector version is switched, and both forecast modes
// (point and 7-day) are executed and persisted.

#include "parking/Analytics.hpp"
#include "parking/Database.hpp"
#include "parking/TimeUtils.hpp"
#include "parking/ui/MainWindow.hpp"
#include "parking/ui/Widgets.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTimeEdit>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QWidget>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL line " << line << ": " << expression << std::endl;
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

template <typename T>
T* findByAccessibleName(QWidget& root, const char* name) {
    const QString target = QString::fromUtf8(name);
    for (T* widget : root.findChildren<T*>()) {
        if (widget->accessibleName() == target) {
            return widget;
        }
    }
    return nullptr;
}

bool anyLabelContains(const QWidget& root, const QString& needle) {
    for (const QLabel* label : root.findChildren<QLabel*>()) {
        if (label->text().contains(needle)) {
            return true;
        }
    }
    return false;
}

void writeUtf8File(const QString& path, const QString& content) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    file.write(content.toUtf8());
}

parking::FrameObservation makeObservation(int index, std::time_t time, double level,
                                          const std::string& prefix) {
    parking::FrameObservation observation;
    observation.imageName = prefix + "_" + std::to_string(index) + ".jpg";
    observation.imagePath = "data/input/" + observation.imageName;
    observation.capturedAt = parking::formatIso(time);
    observation.capturedEpoch = time;
    observation.total = static_cast<int>(std::lround(level));
    const int zone1 = static_cast<int>(std::lround(level * 0.8));
    observation.zoneCounts = {{"zone_1", zone1}, {"zone_2", observation.total - zone1}};
    observation.meanConfidence = 0.85;
    observation.lowConfidenceRatio = 0.0;
    observation.qualityFlags = "synthetic";
    return observation;
}

double syntheticLevel(std::time_t time, int day, double factor) {
    const int hour = parking::hourOfDay(time);
    const int dow = parking::dayOfWeek(time);
    double level = 45.0 + 35.0 * std::sin((static_cast<double>(hour) - 6.0) / 24.0 * 2.0 * 3.14159265);
    if (hour < 5 || hour >= 23) {
        level *= 0.25;
    }
    if (dow == 0 || dow == 6) {
        level *= 0.6;
    }
    level *= 1.0 + 0.06 * static_cast<double>(day);
    return std::max(0.0, level * factor);
}

std::vector<parking::FrameObservation> buildHistory(std::time_t start, double factor,
                                                    const std::string& prefix) {
    std::vector<parking::FrameObservation> observations;
    for (int day = 0; day < 5; ++day) {
        for (int minute = 0; minute < 24 * 60; minute += 10) {
            const std::time_t time = parking::addMinutes(start, day * 24 * 60 + minute);
            observations.push_back(
                makeObservation(static_cast<int>(observations.size()), time,
                                syntheticLevel(time, day, factor), prefix));
        }
    }
    return observations;
}

int insertVersion(parking::Database& database, const std::string& name, const std::string& sha,
                  const std::vector<parking::FrameObservation>& observations) {
    parking::DetectorVersion version;
    version.name = name;
    version.path = "models/test.onnx";
    version.sha256 = sha;
    version.paramsJson = "{\"test\":true}";
    version.qualityNote = "UI test quality note";
    version.createdAt = parking::formatIso(parking::now());
    const int versionId = database.upsertDetectorVersion(version);

    parking::BatchRecord batch;
    batch.startedAt = version.createdAt;
    batch.sourceDir = "data/input";
    batch.outputDir = "data/runs/ui-test";
    batch.detectorVersionId = versionId;
    batch.status = "running";
    batch.imagesTotal = static_cast<int>(observations.size());
    batch.note = "ui test";
    const int batchId = database.beginBatch(batch);
    for (const auto& observation : observations) {
        database.upsertObservation(observation, batchId, versionId);
    }
    database.finishBatch(batchId, "completed", static_cast<int>(observations.size()), 0,
                         "ui test finished");
    return versionId;
}

}  // namespace

int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
    QApplication app(argc, argv);

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        std::cerr << "Cannot create temporary directory" << std::endl;
        return 2;
    }
    const QString rootPath = QDir(tempDir.path()).filePath(QString::fromUtf8("Тест UI"));
    QDir().mkpath(rootPath + "/config");
    QDir().mkpath(rootPath + "/data/input");

    const QString appYaml = rootPath + "/config/app.yaml";
    writeUtf8File(appYaml, QString::fromUtf8(R"YAML(database: data/parking.db
detector_config: config/settings.yaml
capacity:
  total: 100
  zones:
    zone_1: 80
    zone_2: 20
quality:
  low_confidence: 0.5
  low_confidence_ratio: 0.3
  detector_note: "UI тест: счётчики детектора, не эталонная разметка."
forecasting:
  bin_minutes: 10
  seasonal_period: 144
  min_history_bins: 216
  max_horizon_days: 14
  short_horizon_hours: 4
  backtest_step_minutes: 60
  sarima_enabled: true
)YAML"));
    writeUtf8File(rootPath + "/config/settings.yaml", QString::fromUtf8(R"YAML(paths:
  model: models/test.onnx
  images: data/input
  output: data/output
detector:
  confidence: 0.25
  mode: whole
preview:
  enabled: true
  every_n: 5
zones: []
)YAML"));

    const std::time_t start = parking::makeLocalTime(2026, 11, 16, 0, 0, 0);  // Monday
    const auto historyA = buildHistory(start, 1.0, "frameA");
    const auto historyB = buildHistory(start, 0.8, "frameB");
    CHECK(historyA.size() == 720u);

    const std::filesystem::path dbPath =
        std::filesystem::u8path((rootPath + "/data/parking.db").toUtf8().constData());
    int versionA = 0;
    int versionB = 0;
    {
        parking::Database database(dbPath);
        versionA = insertVersion(database, "UI test A", "ui-test-sha-a", historyA);
        versionB = insertVersion(database, "UI test B", "ui-test-sha-b", historyB);
        database.setActiveDetectorVersion(versionB);
    }
    CHECK(versionA > 0 && versionB > versionA);

    {
        parking::ui::MainWindow window(appYaml);
        window.show();
        app.processEvents();

        CHECK(window.database() != nullptr);
        CHECK(window.activeVersionId() == versionB);

        auto* tabs = window.findChild<QTabWidget*>();
        CHECK(tabs != nullptr);
        if (tabs == nullptr) {
            return 1;
        }
        CHECK(tabs->count() == 4);
        CHECK(tabs->tabText(0) == QStringLiteral("Покрытие данных"));
        CHECK(tabs->tabText(1) == QStringLiteral("Обработка"));
        CHECK(tabs->tabText(2) == QStringLiteral("История"));
        CHECK(tabs->tabText(3) == QStringLiteral("Прогнозирование"));
        CHECK(window.findChild<QTableWidget*>("coverage.timeline") != nullptr);
        auto* coverageVersion = findByAccessibleName<QComboBox>(window, "coverage.version");
        CHECK(coverageVersion != nullptr && coverageVersion->count() == 2);
        if (coverageVersion != nullptr) {
            const int versionAIndex = coverageVersion->findData(versionA);
            CHECK(versionAIndex >= 0);
            if (versionAIndex >= 0) {
                coverageVersion->setCurrentIndex(versionAIndex);
                app.processEvents();
                CHECK(window.activeVersionId() == versionA);
                const int versionBIndex = coverageVersion->findData(versionB);
                if (versionBIndex >= 0) {
                    coverageVersion->setCurrentIndex(versionBIndex);
                    app.processEvents();
                }
            }
        }

        // --- Overview, active version B -----------------------------------
        auto* latest = findByAccessibleName<QLabel>(window, "overview.latest");
        auto* frames = findByAccessibleName<QLabel>(window, "overview.frames");
        auto* dbValue = findByAccessibleName<QLabel>(window, "overview.db");
        auto* quality = findByAccessibleName<QLabel>(window, "overview.quality");
        auto* overviewZones = window.findChild<QTableWidget*>("overview.zoneTable");
        auto* overviewWarnings = window.findChild<QWidget*>("overview.warnings");
        CHECK(latest != nullptr && frames != nullptr && dbValue != nullptr && quality != nullptr);
        CHECK(overviewZones != nullptr && overviewWarnings != nullptr);
        if (latest != nullptr && frames != nullptr) {
            CHECK(latest->text() == QString::number(historyB.back().total));
            CHECK(frames->text() == QString::number(historyB.size()));
        }
        if (dbValue != nullptr) {
            CHECK(dbValue->text() == QStringLiteral("Норма"));
        }
        if (quality != nullptr) {
            CHECK(quality->text().contains(QStringLiteral("бинов")));
            CHECK(quality->text().contains(QStringLiteral("полных дней: 5")));
        }
        if (overviewZones != nullptr) {
            CHECK(overviewZones->rowCount() == 2);
        }
        if (overviewWarnings != nullptr) {
            CHECK(anyLabelContains(*overviewWarnings, QStringLiteral("выходн")));
            CHECK(anyLabelContains(*overviewWarnings, QStringLiteral("детектора")));
        }

        // --- History and statistics ---------------------------------------
        tabs->setCurrentIndex(2);
        app.processEvents();

        auto* historyInfo = findByAccessibleName<QLabel>(window, "history.info");
        auto* historyWarning = findByAccessibleName<QLabel>(window, "history.warning");
        auto* historyMean = findByAccessibleName<QLabel>(window, "history.mean");
        auto* historyMin = findByAccessibleName<QLabel>(window, "history.min");
        auto* historyMax = findByAccessibleName<QLabel>(window, "history.max");
        auto* historyBusiestHour = findByAccessibleName<QLabel>(window, "history.busiestHour");
        CHECK(historyInfo != nullptr && historyWarning != nullptr && historyMean != nullptr);
        CHECK(historyMin != nullptr && historyMax != nullptr && historyBusiestHour != nullptr);
        if (historyInfo != nullptr) {
            CHECK(historyInfo->text().contains(QStringLiteral("UI test B")));
            CHECK(historyInfo->text().contains(QStringLiteral("бинов: 720")));
        }
        if (historyWarning != nullptr) {
            CHECK(historyWarning->text().contains(QStringLiteral("выходн")));
        }
        if (historyMean != nullptr) {
            CHECK(historyMean->text() != QStringLiteral("—"));
            CHECK(historyMin->text() != QStringLiteral("—"));
            CHECK(historyMax->text() != QStringLiteral("—"));
            CHECK(historyBusiestHour->text() != QStringLiteral("—"));
        }
        auto* historyZoneTable = window.findChild<QTableWidget*>("history.zoneTable");
        auto* historyWeekdayTable = window.findChild<QTableWidget*>("history.weekdayTable");
        CHECK(historyZoneTable != nullptr && historyWeekdayTable != nullptr);
        if (historyZoneTable != nullptr) {
            CHECK(historyZoneTable->rowCount() == 2);
        }
        if (historyWeekdayTable != nullptr) {
            CHECK(historyWeekdayTable->rowCount() == 7);
            CHECK(historyWeekdayTable->item(5, 1) != nullptr &&
                  historyWeekdayTable->item(5, 1)->text() == QStringLiteral("нет данных"));
            CHECK(historyWeekdayTable->item(0, 4) != nullptr &&
                  historyWeekdayTable->item(0, 4)->text() != QStringLiteral("0"));
        }

        auto* compareFromA = findByAccessibleName<QDateTimeEdit>(window, "history.compareFromA");
        auto* compareToA = findByAccessibleName<QDateTimeEdit>(window, "history.compareToA");
        auto* compareFromB = findByAccessibleName<QDateTimeEdit>(window, "history.compareFromB");
        auto* compareToB = findByAccessibleName<QDateTimeEdit>(window, "history.compareToB");
        auto* compareButton = findByAccessibleName<QPushButton>(window, "history.compareButton");
        auto* compareResult = findByAccessibleName<QLabel>(window, "history.compareResult");
        CHECK(compareFromA != nullptr && compareToA != nullptr && compareFromB != nullptr &&
              compareToB != nullptr && compareButton != nullptr && compareResult != nullptr);
        if (compareFromA != nullptr && compareToA != nullptr && compareFromB != nullptr &&
            compareToB != nullptr && compareButton != nullptr && compareResult != nullptr) {
            compareFromA->setDateTime(QDateTime::fromSecsSinceEpoch(start));
            compareToA->setDateTime(QDateTime::fromSecsSinceEpoch(start + 86400 - 1));
            compareFromB->setDateTime(QDateTime::fromSecsSinceEpoch(start + 86400));
            compareToB->setDateTime(QDateTime::fromSecsSinceEpoch(start + 2 * 86400 - 1));
            compareButton->click();
            app.processEvents();
            CHECK(compareResult->text().contains(QStringLiteral("Разница B − A")));
            CHECK(!compareResult->text().contains(QStringLiteral("нужны данные")));
        }

        // Version switch through the History tab selector (A is the older version).
        auto* versionCombo = findByAccessibleName<QComboBox>(window, "history.version");
        CHECK(versionCombo != nullptr);
        if (versionCombo != nullptr) {
            CHECK(versionCombo->count() == 2);
            const int indexA = versionCombo->findData(versionA);
            CHECK(indexA >= 0);
            if (indexA >= 0) {
                versionCombo->setCurrentIndex(indexA);
                app.processEvents();
                CHECK(window.activeVersionId() == versionA);
                auto* infoAfterSwitch = findByAccessibleName<QLabel>(window, "history.info");
                CHECK(infoAfterSwitch != nullptr &&
                      infoAfterSwitch->text().contains(QStringLiteral("UI test A")));
                tabs->setCurrentIndex(0);
                app.processEvents();
                auto* latestAfterSwitch = findByAccessibleName<QLabel>(window, "overview.latest");
                CHECK(latestAfterSwitch != nullptr &&
                      latestAfterSwitch->text() == QString::number(historyA.back().total));
            }
        }

        // --- Processing tab (GUI construction; no YOLO run) ----------------
        tabs->setCurrentIndex(1);
        app.processEvents();
        auto* processingSummary = findByAccessibleName<QLabel>(window, "processing.summary");
        auto* processingFolder = findByAccessibleName<QLineEdit>(window, "processing.folder");
        auto* processingForce = findByAccessibleName<QCheckBox>(window, "processing.force");
        CHECK(processingSummary != nullptr && processingFolder != nullptr);
        CHECK(processingForce != nullptr && !processingForce->isChecked());
        if (processingFolder != nullptr) {
            CHECK(processingFolder->text().contains(QStringLiteral("data/input")) ||
                  processingFolder->text().contains(QStringLiteral("data\\input")));
        }

        // --- Forecast tab: both modes run automatically on first show ------
        tabs->setCurrentIndex(3);
        app.processEvents();

        auto* pointValue = findByAccessibleName<QLabel>(window, "forecast.point.value");
        auto* pointBounds = findByAccessibleName<QLabel>(window, "forecast.point.bounds");
        auto* pointMethod = findByAccessibleName<QLabel>(window, "forecast.point.method");
        auto* pointZones = window.findChild<QTableWidget*>("forecast.point.zones");
        auto* pointScores = window.findChild<QTableWidget*>("forecast.point.scores");
        CHECK(pointValue != nullptr && pointBounds != nullptr && pointMethod != nullptr);
        CHECK(pointZones != nullptr && pointScores != nullptr);
        if (pointValue != nullptr) {
            CHECK(pointValue->text().contains(QStringLiteral("авто")));
            CHECK(pointValue->text().contains(QStringLiteral("%")));
        }
        if (pointBounds != nullptr) {
            CHECK(pointBounds->text().contains(QStringLiteral("Границы")));
        }
        if (pointMethod != nullptr) {
            CHECK(pointMethod->text().contains(QStringLiteral("Метод")));
            CHECK(pointMethod->text().contains(QStringLiteral("Надёжность")));
        }
        if (pointZones != nullptr) {
            CHECK(pointZones->rowCount() == 2);
        }
        if (pointScores != nullptr) {
            CHECK(pointScores->rowCount() >= 4);
        }

        auto* weekSummary = findByAccessibleName<QLabel>(window, "forecast.week.summary");
        auto* weekBest = findByAccessibleName<QLabel>(window, "forecast.week.best");
        auto* weekTable = window.findChild<QTableWidget*>("forecast.week.table");
        auto* weekZoneTable = window.findChild<QTableWidget*>("forecast.week.zones");
        auto* weekScores = window.findChild<QTableWidget*>("forecast.week.scores");
        auto* weekHourTable = window.findChild<QTableWidget*>("forecast.week.hourTable");
        auto* weekWarnings = window.findChild<QWidget*>("forecast.week.warnings");
        CHECK(weekSummary != nullptr && weekBest != nullptr && weekTable != nullptr);
        CHECK(weekZoneTable != nullptr && weekScores != nullptr && weekHourTable != nullptr);
        CHECK(weekWarnings != nullptr);
        if (weekSummary != nullptr) {
            CHECK(weekSummary->text().contains(QStringLiteral("Средняя заполняемость")));
        }
        if (weekBest != nullptr) {
            CHECK(weekBest->text().contains(QStringLiteral("Самый загруженный день")));
            CHECK(weekBest->text().contains(QStringLiteral("Самый свободный день")));
        }
        if (weekTable != nullptr) {
            CHECK(weekTable->rowCount() == 7);
            CHECK(weekTable->item(0, 1) != nullptr &&
                  weekTable->item(0, 1)->text().contains(QStringLiteral("не изучен")));
        }
        if (weekZoneTable != nullptr) {
            CHECK(weekZoneTable->rowCount() == 2);
        }
        if (weekScores != nullptr) {
            CHECK(weekScores->rowCount() >= 4);
        }
        if (weekHourTable != nullptr) {
            CHECK(weekHourTable->rowCount() == 24);
            CHECK(weekHourTable->columnCount() >= 5);
        }
        if (weekWarnings != nullptr) {
            CHECK(anyLabelContains(*weekWarnings, QStringLiteral("выходн")));
        }

        // Point forecast on a specific zone and future time (button path).
        auto* pointZone = findByAccessibleName<QComboBox>(window, "forecast.point.zone");
        auto* pointTime = findByAccessibleName<QDateTimeEdit>(window, "forecast.point.time");
        auto* pointButton = findByAccessibleName<QPushButton>(window, "forecast.point.button");
        CHECK(pointZone != nullptr && pointTime != nullptr && pointButton != nullptr);
        if (pointZone != nullptr && pointTime != nullptr && pointButton != nullptr) {
            const int zoneIndex = pointZone->findData(QStringLiteral("zone_1"));
            CHECK(zoneIndex >= 0);
            if (zoneIndex >= 0) {
                pointZone->setCurrentIndex(zoneIndex);
            }
            pointTime->setDateTime(QDateTime::fromSecsSinceEpoch(
                parking::addMinutes(historyA.back().capturedEpoch, 60)));
            pointButton->click();
            app.processEvents();
            auto* zoneValue = findByAccessibleName<QLabel>(window, "forecast.point.value");
            CHECK(zoneValue != nullptr &&
                  zoneValue->text().contains(QStringLiteral("авто")));
            auto* zoneTable = window.findChild<QTableWidget*>("forecast.point.zones");
            CHECK(zoneTable != nullptr && zoneTable->rowCount() == 1);
        }

        // Forecast history was persisted (2 automatic runs + at least 1 manual).
        {
            parking::Database reader(dbPath);
            const auto stored = reader.recentForecasts(50);
            int pointCount = 0;
            int dailyCount = 0;
            for (const auto& item : stored) {
                if (item.mode == "point") {
                    ++pointCount;
                } else if (item.mode == "daily") {
                    ++dailyCount;
                }
                CHECK(!item.detailsJson.empty());
            }
            CHECK(pointCount >= 2);
            CHECK(dailyCount >= 1);
        }

        window.close();
        app.processEvents();
    }

    if (failures == 0) {
        std::cout << "UI smoke test passed" << std::endl;
        return 0;
    }
    std::cerr << "UI smoke test failed: " << failures << " check(s)" << std::endl;
    return 1;
}
