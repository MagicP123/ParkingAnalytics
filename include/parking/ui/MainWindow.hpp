#ifndef PARKING_UI_MAINWINDOW_HPP
#define PARKING_UI_MAINWINDOW_HPP

#include "parking/AppSettings.hpp"
#include "parking/Database.hpp"

#include <QMainWindow>
#include <QStringList>

#include <memory>
#include <string>
#include <vector>

class QLabel;
class QTabWidget;

namespace parking::ui {

class OverviewTab;
class ProcessingTab;
class HistoryTab;
class ForecastTab;
class DataCoverageTab;

class MainWindow : public QMainWindow {
public:
    explicit MainWindow(const QString& configPath = QString());
    ~MainWindow() override;

    const AppSettings& settings() const { return settings_; }
    Database* database() { return database_.get(); }
    const QString& databaseError() const { return databaseError_; }
    int activeVersionId() const { return activeVersionId_; }
    void setActiveVersion(int versionId);
    std::vector<FrameObservation> activeObservations() const;
    std::vector<DetectorVersion> detectorVersions() const;
    std::string activeVersionName() const;
    QStringList availableZones() const;
    void notifyDataChanged();
    void processRange(const std::filesystem::path& folder, std::time_t from, std::time_t to,
                      bool replaceExisting, int detectorVersionId = 0);
    void updateHeaderStatus();

private:
    void onTabChanged(int index);
    void refreshAllTabs();

    AppSettings settings_;
    QString configError_;
    std::unique_ptr<Database> database_;
    QString databaseError_;
    int activeVersionId_ = 0;

    QTabWidget* tabs_ = nullptr;
    QLabel* headerStatus_ = nullptr;
    QLabel* dbBadge_ = nullptr;
    OverviewTab* overviewTab_ = nullptr;
    ProcessingTab* processingTab_ = nullptr;
    HistoryTab* historyTab_ = nullptr;
    ForecastTab* forecastTab_ = nullptr;
    DataCoverageTab* dataCoverageTab_ = nullptr;
};

}  // namespace parking::ui

#endif
