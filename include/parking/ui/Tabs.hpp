#ifndef PARKING_UI_TABS_HPP
#define PARKING_UI_TABS_HPP

#include "parking/Analytics.hpp"
#include "parking/Batch.hpp"
#include "parking/Database.hpp"
#include "parking/Forecast.hpp"
#include "parking/ui/Charts.hpp"

#include <QDateTime>
#include <QMutex>
#include <QString>
#include <QWidget>

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

class QCheckBox;
class QCalendarWidget;
class QComboBox;
class QDateEdit;
class QDateTimeEdit;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTimer;
class QTimeEdit;
class QVBoxLayout;

namespace parking {
struct FrameObservation;
}

namespace parking::ui {

class MainWindow;
class LineChartWidget;
class BarChartWidget;

class OverviewTab : public QWidget {
public:
    explicit OverviewTab(MainWindow* window);
    void refresh();

private:
    MainWindow* window_;
    QLabel* latestValue_ = nullptr;
    QLabel* latestCaption_ = nullptr;
    QLabel* occupancyValue_ = nullptr;
    QLabel* occupancyCaption_ = nullptr;
    QLabel* framesValue_ = nullptr;
    QLabel* framesCaption_ = nullptr;
    QLabel* dbValue_ = nullptr;
    QLabel* dbCaption_ = nullptr;
    QLabel* versionLabel_ = nullptr;
    QLabel* dbErrorBanner_ = nullptr;
    QTableWidget* zoneTable_ = nullptr;
    LineChartWidget* miniChart_ = nullptr;
    QWidget* warningsContainer_ = nullptr;
    QVBoxLayout* warningsLayout_ = nullptr;
};

class ProcessingTab : public QWidget {
public:
    explicit ProcessingTab(MainWindow* window);
    ~ProcessingTab() override;
    void refresh();
    void processRange(const std::filesystem::path& folder, std::time_t from,
                      std::time_t to, bool replaceExisting, int detectorVersionId = 0);

private:
    void browseFolder();
    void browseModel();
    void startProcessing();
    void cancelProcessing();
    void importCsv();
    void pollWorker();
    void handleFinished(const BatchResult& result);
    void appendLog(const QString& line);
    void fillResults(const BatchResult& result);
    void openOutputFolder();
    void refreshVersions();
    void compareVersions();

    MainWindow* window_;
    QLineEdit* folderEdit_ = nullptr;
    QLineEdit* modelEdit_ = nullptr;
    QDoubleSpinBox* confidenceSpin_ = nullptr;
    QComboBox* modeCombo_ = nullptr;
    QCheckBox* previewCheck_ = nullptr;
    QCheckBox* forceCheck_ = nullptr;
    QPushButton* startButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
    QPushButton* previewButton_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QLabel* progressLabel_ = nullptr;
    QLabel* summaryLabel_ = nullptr;
    QPlainTextEdit* logEdit_ = nullptr;
    QTableWidget* resultTable_ = nullptr;
    QComboBox* compareACombo_ = nullptr;
    QComboBox* compareBCombo_ = nullptr;
    QLabel* compareLabel_ = nullptr;
    std::vector<DetectorVersion> versions_;

    std::thread worker_;
    std::atomic<bool> cancel_{false};
    QMutex mutex_;
    int progressCurrent_ = 0;
    int progressTotal_ = 0;
    int progressProcessed_ = 0;
    int progressAlreadyProcessed_ = 0;
    int progressSkipped_ = 0;
    int progressCars_ = 0;
    QString progressFile_;
    bool workerFinished_ = false;
    BatchResult workerResult_;
    QTimer* pollTimer_ = nullptr;

    QDateTime runStarted_;
    std::filesystem::path pendingSourceDir_;
    std::filesystem::path pendingOutputDir_;
    std::filesystem::path pendingMarkedOutputDir_;
    std::filesystem::path pendingModelPath_;
    double pendingConfidence_ = 0.5;
    QString pendingMode_;
    std::string pendingModelDigest_;
    std::string pendingParamsJson_;
    std::string pendingVersionSha_;
    std::time_t pendingRangeFrom_ = 0;
    std::time_t pendingRangeTo_ = 0;
    bool pendingReplaceRange_ = false;
    std::string pendingSelectedParamsJson_;
    int pendingDetectorVersionId_ = 0;
};

class DataCoverageTab : public QWidget {
public:
    explicit DataCoverageTab(MainWindow* window);
    void refresh();
private:
    void refreshSelectedDay();
    void browseFolder();
    void processSelectedRange();
    void selectActiveVersion();
    void applyDayVersion();
    void refreshVersionSelectors();
    MainWindow* window_;
    QCalendarWidget* calendar_ = nullptr;
    QLabel* summaryLabel_ = nullptr;
    QLabel* detailLabel_ = nullptr;
    QTableWidget* timeline_ = nullptr;
    QLineEdit* folderEdit_ = nullptr;
    QComboBox* versionCombo_ = nullptr;
    QComboBox* dayVersionCombo_ = nullptr;
    QPushButton* applyDayVersionButton_ = nullptr;
    QCheckBox* replaceCheck_ = nullptr;
    QTimeEdit* fromTime_ = nullptr;
    QTimeEdit* toTime_ = nullptr;
    QPushButton* processButton_ = nullptr;
};

class HistoryTab : public QWidget {
public:
    explicit HistoryTab(MainWindow* window);
    void refresh();

private:
    void applyPeriod();
    void applyPreset();
    void comparePeriods();
    void switchVersion();
    void fillZoneTable(const std::vector<FrameObservation>& observations);
    void fillHourChart(const std::vector<Bin>& bins);
    void fillWeekdayTable(const std::vector<Bin>& bins);

    MainWindow* window_;
    QComboBox* presetCombo_ = nullptr;
    QDateTimeEdit* fromEdit_ = nullptr;
    QDateTimeEdit* toEdit_ = nullptr;
    QComboBox* zoneCombo_ = nullptr;
    QComboBox* versionCombo_ = nullptr;
    QLabel* infoLabel_ = nullptr;
    QLabel* warningLabel_ = nullptr;

    QLabel* meanValue_ = nullptr;
    QLabel* minValue_ = nullptr;
    QLabel* maxValue_ = nullptr;
    QLabel* occupancyValue_ = nullptr;
    QLabel* busiestHourValue_ = nullptr;
    QLabel* busiestDayValue_ = nullptr;

    LineChartWidget* countChart_ = nullptr;
    LineChartWidget* occupancyChart_ = nullptr;
    BarChartWidget* hourChart_ = nullptr;
    QTableWidget* zoneTable_ = nullptr;
    QTableWidget* weekdayTable_ = nullptr;

    QDateTimeEdit* compareFromA_ = nullptr;
    QDateTimeEdit* compareToA_ = nullptr;
    QDateTimeEdit* compareFromB_ = nullptr;
    QDateTimeEdit* compareToB_ = nullptr;
    QLabel* compareResult_ = nullptr;

    std::vector<FrameObservation> observations_;
    std::time_t dataFirst_ = 0;
    std::time_t dataLast_ = 0;
    bool updating_ = false;
};

class ForecastTab : public QWidget {
public:
    explicit ForecastTab(MainWindow* window);
    void refresh();
    void onShown();

private:
    void runPoint();
    void runWeek();
    void fillWeekDetail(int index);
    void fillScores(QTableWidget* table, const std::vector<ModelScore>& scores);
    void fillZoneForecast(QTableWidget* table, const ForecastResult& result);
    void fillWarnings(QVBoxLayout* layout, const QWidget* container,
                      const std::vector<std::string>& warnings, const QString& qualityNote);
    std::string selectedZone(QComboBox* combo) const;
    std::time_t defaultPointTime() const;
    void saveForecast(const ForecastResult& result);

    MainWindow* window_;
    QLabel* infoLabel_ = nullptr;

    QDateTimeEdit* pointTimeEdit_ = nullptr;
    QComboBox* pointZoneCombo_ = nullptr;
    QPushButton* pointButton_ = nullptr;
    QLabel* pointValueLabel_ = nullptr;
    QLabel* pointMetaLabel_ = nullptr;
    QLabel* pointBoundsLabel_ = nullptr;
    QLabel* pointMethodLabel_ = nullptr;
    QLabel* pointStatusLabel_ = nullptr;
    QTableWidget* pointZoneTable_ = nullptr;
    QTableWidget* pointScoresTable_ = nullptr;
    QWidget* pointWarningsContainer_ = nullptr;
    QVBoxLayout* pointWarningsLayout_ = nullptr;
    ForecastResult lastPoint_;

    QDateEdit* weekDateEdit_ = nullptr;
    QComboBox* weekZoneCombo_ = nullptr;
    QPushButton* weekButton_ = nullptr;
    QLabel* weekSummaryLabel_ = nullptr;
    QLabel* weekMetaLabel_ = nullptr;
    QLabel* weekBestLabel_ = nullptr;
    LineChartWidget* weekChart_ = nullptr;
    QTableWidget* weekTable_ = nullptr;
    QTableWidget* weekZoneTable_ = nullptr;
    QTableWidget* weekScoresTable_ = nullptr;
    QComboBox* weekDayCombo_ = nullptr;
    BarChartWidget* weekHourChart_ = nullptr;
    QTableWidget* weekHourTable_ = nullptr;
    QWidget* weekWarningsContainer_ = nullptr;
    QVBoxLayout* weekWarningsLayout_ = nullptr;
    ForecastResult lastWeek_;
    bool updatingDayCombo_ = false;

    bool initialized_ = false;
};

}  // namespace parking::ui

#endif
