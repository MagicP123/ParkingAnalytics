#include "parking/ui/MainWindow.hpp"

#include "parking/ui/Tabs.hpp"
#include "parking/ui/Widgets.hpp"

#include <QApplication>
#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <set>
#include <algorithm>

namespace parking::ui {
namespace {

QString findConfigPath(const QString& requested) {
    if (!requested.isEmpty()) {
        return requested;
    }
    const QString cwdCandidate = QDir::current().filePath("config/app.yaml");
    if (QFileInfo::exists(cwdCandidate)) {
        return cwdCandidate;
    }
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath("../config/app.yaml"),
        QDir(appDir).filePath("../../config/app.yaml"),
        QDir(appDir).filePath("../../../config/app.yaml"),
    };
    for (const QString& candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return QDir::cleanPath(candidate);
        }
    }
    return "config/app.yaml";
}

}  // namespace

MainWindow::MainWindow(const QString& configPath) {
    const QString resolved = findConfigPath(configPath);
    try {
        settings_ = AppSettings::load(std::filesystem::u8path(resolved.toStdString()));
    } catch (const std::exception& error) {
        configError_ = QString::fromUtf8(error.what());
        settings_ = AppSettings{};
        settings_.rootDir = std::filesystem::current_path();
        settings_.databasePath = settings_.rootDir / "data" / "parking.db";
        settings_.detectorConfigPath = settings_.rootDir / "config" / "settings.yaml";
        settings_.capacity.zones = {{"zone_1", 94.0}, {"zone_2", 18.0}};
    }

    if (!configError_.isEmpty()) {
        databaseError_ = "Ошибка конфигурации: " + configError_;
    } else {
        try {
            database_ = std::make_unique<Database>(settings_.databasePath);
            activeVersionId_ = database_->activeDetectorVersion();
        } catch (const std::exception& error) {
            database_.reset();
            databaseError_ = QString::fromUtf8(error.what());
        }
    }

    setWindowTitle(QStringLiteral("ParkingAnalytics — аналитика и прогнозирование парковки"));
    resize(1380, 920);
    setMinimumSize(1120, 720);

    auto* root = new QWidget(this);
    root->setObjectName("appRoot");
    auto* rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    auto* header = new QFrame(root);
    header->setObjectName("headerBar");
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(22, 12, 22, 12);
    headerLayout->setSpacing(12);

    auto* titleLayout = new QVBoxLayout();
    titleLayout->setSpacing(1);
    auto* title = new QLabel(QStringLiteral("ParkingAnalytics"), header);
    title->setObjectName("appTitle");
    auto* subtitle = new QLabel(
        QStringLiteral("Аналитика загруженности парковки, история наблюдений и прогнозирование"),
        header);
    subtitle->setObjectName("appSubtitle");
    titleLayout->addWidget(title);
    titleLayout->addWidget(subtitle);
    headerLayout->addLayout(titleLayout);
    headerLayout->addStretch(1);

    headerStatus_ = new QLabel(header);
    headerStatus_->setObjectName("headerStatus");
    headerLayout->addWidget(headerStatus_);

    dbBadge_ = new QLabel(header);
    dbBadge_->setObjectName(database_ ? "dbBadgeOk" : "dbBadgeError");
    dbBadge_->setText(database_ ? QStringLiteral("БД подключена") : QStringLiteral("БД недоступна"));
    headerLayout->addWidget(dbBadge_);

    auto* refreshButton = new QPushButton(QStringLiteral("Обновить"), header);
    refreshButton->setObjectName("secondaryButton");
    QObject::connect(refreshButton, &QPushButton::clicked, this, [this]() { refreshAllTabs(); });
    headerLayout->addWidget(refreshButton);
    rootLayout->addWidget(header);

    auto* content = new QWidget(root);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(20, 12, 20, 12);
    contentLayout->setSpacing(8);

    tabs_ = new QTabWidget(content);
    tabs_->setDocumentMode(true);
    tabs_->setUsesScrollButtons(false);

    overviewTab_ = new OverviewTab(this);
    processingTab_ = new ProcessingTab(this);
    historyTab_ = new HistoryTab(this);
    forecastTab_ = new ForecastTab(this);
    dataCoverageTab_ = new DataCoverageTab(this);

    tabs_->addTab(dataCoverageTab_, QStringLiteral("Покрытие данных"));
    tabs_->addTab(processingTab_, QStringLiteral("Обработка"));
    tabs_->addTab(historyTab_, QStringLiteral("История"));
    tabs_->addTab(forecastTab_, QStringLiteral("Прогнозирование"));
    tabs_->setCurrentIndex(0);
    contentLayout->addWidget(tabs_);
    rootLayout->addWidget(content, 1);

    setCentralWidget(root);
    setStyleSheet(appStyleSheet());

    QObject::connect(tabs_, &QTabWidget::currentChanged, this,
                     [this](int index) { onTabChanged(index); });

    refreshAllTabs();
    onTabChanged(0);
}

MainWindow::~MainWindow() = default;

void MainWindow::setActiveVersion(int versionId) {
    if (!database_ || versionId <= 0 || versionId == activeVersionId_) {
        return;
    }
    try {
        database_->setActiveDetectorVersion(versionId);
        activeVersionId_ = versionId;
    } catch (const std::exception& error) {
        databaseError_ = QString::fromUtf8(error.what());
    }
    notifyDataChanged();
}

std::vector<FrameObservation> MainWindow::activeObservations() const {
    if (!database_ || activeVersionId_ <= 0) {
        return {};
    }
    try {
        auto rows = database_->observationsForVersion(activeVersionId_);
        rows.erase(std::remove_if(rows.begin(), rows.end(), [](const FrameObservation& row) {
            return row.qualityFlags.find("capture_time_from_") != std::string::npos;
        }), rows.end());
        return rows;
    } catch (const std::exception&) {
        return {};
    }
}

std::vector<DetectorVersion> MainWindow::detectorVersions() const {
    if (!database_) {
        return {};
    }
    try {
        return database_->detectorVersions();
    } catch (const std::exception&) {
        return {};
    }
}

std::string MainWindow::activeVersionName() const {
    if (activeVersionId_ <= 0) {
        return "нет данных";
    }
    for (const auto& version : detectorVersions()) {
        if (version.id == activeVersionId_) {
            return version.name;
        }
    }
    return "версия #" + std::to_string(activeVersionId_);
}

QStringList MainWindow::availableZones() const {
    std::set<std::string> names;
    for (const auto& [name, capacity] : settings_.capacity.zones) {
        (void)capacity;
        names.insert(name);
    }
    for (const auto& observation : activeObservations()) {
        for (const auto& [name, count] : observation.zoneCounts) {
            (void)count;
            names.insert(name);
        }
    }
    QStringList result;
    for (const auto& name : names) {
        result << QString::fromStdString(name);
    }
    return result;
}

void MainWindow::notifyDataChanged() {
    if (database_) {
        try {
            activeVersionId_ = database_->activeDetectorVersion();
        } catch (const std::exception& error) {
            databaseError_ = QString::fromUtf8(error.what());
        }
    }
    refreshAllTabs();
}

void MainWindow::processRange(const std::filesystem::path& folder, std::time_t from,
                              std::time_t to, bool replaceExisting, int detectorVersionId) {
    if (processingTab_ != nullptr) {
        processingTab_->processRange(folder, from, to, replaceExisting, detectorVersionId);
        tabs_->setCurrentWidget(processingTab_);
    }
}

void MainWindow::refreshAllTabs() {
    if (database_) {
        try {
            if (activeVersionId_ <= 0) {
                activeVersionId_ = database_->activeDetectorVersion();
            }
        } catch (const std::exception& error) {
            databaseError_ = QString::fromUtf8(error.what());
        }
    }
    if (overviewTab_ != nullptr) {
        overviewTab_->refresh();
    }
    if (historyTab_ != nullptr) {
        historyTab_->refresh();
    }
    if (forecastTab_ != nullptr) {
        forecastTab_->refresh();
    }
    if (processingTab_ != nullptr) {
        processingTab_->refresh();
    }
    if (dataCoverageTab_ != nullptr) {
        dataCoverageTab_->refresh();
    }
    if (tabs_ != nullptr && tabs_->currentIndex() == 3 && forecastTab_ != nullptr) {
        forecastTab_->onShown();
    }
    updateHeaderStatus();
}

void MainWindow::onTabChanged(int index) {
    if (index == 0 && dataCoverageTab_ != nullptr) {
        dataCoverageTab_->refresh();
    } else if (index == 1 && processingTab_ != nullptr) {
        processingTab_->refresh();
    } else if (index == 2 && historyTab_ != nullptr) {
        historyTab_->refresh();
    } else if (index == 3 && forecastTab_ != nullptr) {
        forecastTab_->onShown();
    } else if (index == 99 && overviewTab_ != nullptr) {
        overviewTab_->refresh();
    }
}

void MainWindow::updateHeaderStatus() {
    if (headerStatus_ == nullptr) {
        return;
    }
    const QString versionName = QString::fromUtf8(activeVersionName().c_str());
    headerStatus_->setText(QStringLiteral("Версия детектора: %1").arg(versionName));
    if (database_) {
        dbBadge_->setObjectName("dbBadgeOk");
        dbBadge_->setText(QStringLiteral("БД: %1").arg(
            QString::fromStdString(settings_.databasePath.filename().u8string())));
    } else {
        dbBadge_->setObjectName("dbBadgeError");
        dbBadge_->setText(QStringLiteral("БД недоступна"));
    }
    dbBadge_->style()->unpolish(dbBadge_);
    dbBadge_->style()->polish(dbBadge_);
}

}  // namespace parking::ui
