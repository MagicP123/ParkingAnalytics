#include "parking/ui/MainWindow.hpp"
#include "parking/ui/Tabs.hpp"
#include "parking/ui/Widgets.hpp"

#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QVector>

#include "parking/Analytics.hpp"
#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace parking::ui {
namespace {

QTableWidget* makeTable(const QStringList& headers, QWidget* parent) {
    auto* table = new QTableWidget(parent);
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    configureTable(table);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    return table;
}

void setCell(QTableWidget* table, int row, int column, const QString& text, bool bold = false,
             Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignVCenter) {
    auto* item = new QTableWidgetItem(text);
    item->setTextAlignment(alignment);
    if (bold) {
        QFont font = item->font();
        font.setBold(true);
        item->setFont(font);
    }
    table->setItem(row, column, item);
}

}  // namespace

OverviewTab::OverviewTab(MainWindow* window) : QWidget(window), window_(window) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);

    auto* content = new QWidget(scroll);
    content->setObjectName("appRoot");
    scroll->setWidget(content);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(4, 8, 4, 8);
    layout->setSpacing(14);

    dbErrorBanner_ = makeBanner(QString(), "critical", content);
    dbErrorBanner_->hide();
    layout->addWidget(dbErrorBanner_);

    // Top stat cards.
    auto* cardsLayout = new QHBoxLayout();
    cardsLayout->setSpacing(12);
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Автомобилей сейчас"),
                                        latestValue_, latestCaption_));
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Заполняемость"),
                                        occupancyValue_, occupancyCaption_));
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Обработано фотографий"),
                                        framesValue_, framesCaption_));
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Состояние базы данных"),
                                        dbValue_, dbCaption_));
    layout->addLayout(cardsLayout);

    // Zone table + 24h mini chart.
    auto* middleLayout = new QHBoxLayout();
    middleLayout->setSpacing(14);

    auto* zonePanel = makeCard(content, "panel");
    auto* zoneLayout = new QVBoxLayout(zonePanel);
    zoneLayout->setContentsMargins(14, 12, 14, 14);
    zoneLayout->setSpacing(8);
    zoneLayout->addWidget(makeSectionTitle(QStringLiteral("Показатели по зонам (последний кадр)"),
                                           zonePanel));
    zoneTable_ = makeTable({QStringLiteral("Зона"), QStringLiteral("Авто"), QStringLiteral("Ёмкость"),
                            QStringLiteral("Заполняемость"), QStringLiteral("Доля")},
                           zonePanel);
    zoneTable_->setMinimumHeight(150);
    zoneLayout->addWidget(zoneTable_);
    middleLayout->addWidget(zonePanel, 1);

    auto* chartPanel = makeCard(content, "panel");
    auto* chartLayout = new QVBoxLayout(chartPanel);
    chartLayout->setContentsMargins(10, 10, 10, 10);
    miniChart_ = new LineChartWidget(chartPanel);
    miniChart_->setTitle(QStringLiteral("Динамика за последние 24 часа (среднее за 30 мин)"));
    miniChart_->setUnit(QStringLiteral("автомобилей"));
    miniChart_->setMinimumHeight(210);
    chartLayout->addWidget(miniChart_);
    middleLayout->addWidget(chartPanel, 1);
    layout->addLayout(middleLayout);

    // Quality and warnings.
    auto* warningsPanel = makeCard(content, "panel");
    auto* warningsLayout = new QVBoxLayout(warningsPanel);
    warningsLayout->setContentsMargins(14, 12, 14, 14);
    warningsLayout->setSpacing(8);
    warningsLayout->addWidget(makeSectionTitle(QStringLiteral("Качество данных и предупреждения"),
                                               warningsPanel));
    versionLabel_ = makeMutedLabel(QString(), warningsPanel);
    warningsLayout->addWidget(versionLabel_);
    warningsContainer_ = new QWidget(warningsPanel);
    warningsLayout_ = new QVBoxLayout(warningsContainer_);
    warningsLayout_->setContentsMargins(0, 0, 0, 0);
    warningsLayout_->setSpacing(6);
    warningsLayout->addWidget(warningsContainer_);
    layout->addWidget(warningsPanel);
    layout->addStretch(1);

    dbErrorBanner_->setAccessibleName("overview.dbError");
    latestValue_->setAccessibleName("overview.latest");
    occupancyValue_->setAccessibleName("overview.occupancy");
    framesValue_->setAccessibleName("overview.frames");
    dbValue_->setAccessibleName("overview.db");
    versionLabel_->setAccessibleName("overview.quality");
    zoneTable_->setObjectName("overview.zoneTable");
    warningsContainer_->setObjectName("overview.warnings");
}

void OverviewTab::refresh() {
    if (warningsLayout_ == nullptr) {
        return;
    }
    clearLayout(warningsLayout_);

    const auto addWarning = [&](const QString& text, const QString& severity) {
        warningsLayout_->addWidget(makeBanner(text, severity, warningsContainer_));
    };
    const auto addNote = [&]() {
        addWarning(QString::fromUtf8(window_->settings().quality.detectorNote.c_str()), "warning");
    };

    dbErrorBanner_->setVisible(!window_->databaseError().isEmpty());
    dbErrorBanner_->setText(QStringLiteral("Ошибка базы данных: %1").arg(window_->databaseError()));

    Database* db = window_->database();
    if (db == nullptr) {
        latestValue_->setText("—");
        latestCaption_->setText(QStringLiteral("База данных недоступна"));
        occupancyValue_->setText("—");
        occupancyCaption_->setText(QString());
        framesValue_->setText("0");
        framesCaption_->setText(QStringLiteral("Нет доступа к истории"));
        dbValue_->setText("Ошибка");
        dbCaption_->setText(window_->databaseError());
        zoneTable_->setRowCount(0);
        miniChart_->clear();
        miniChart_->setPlaceholder(QStringLiteral("Нет данных: база данных недоступна"));
        versionLabel_->setText(QStringLiteral("История недоступна."));
        addNote();
        return;
    }

    DatabaseStats stats;
    try {
        stats = db->stats();
    } catch (const std::exception& error) {
        dbErrorBanner_->setVisible(true);
        dbErrorBanner_->setText(QStringLiteral("Ошибка чтения базы данных: %1")
                                    .arg(QString::fromUtf8(error.what())));
    }

    const auto observations = window_->activeObservations();
    const auto& settings = window_->settings();
    const double capacity = std::max(1.0, settings.capacity.total);
    const std::string versionName = window_->activeVersionName();

    // Database card.
    dbValue_->setText(stats.integrityOk ? QStringLiteral("Норма") : QStringLiteral("Проверить"));
    dbCaption_->setText(
        QStringLiteral("SQLite • %1 КБ • версий: %2 • запусков: %3")
            .arg(formatInteger(static_cast<double>(stats.fileBytes) / 1024.0))
            .arg(stats.detectorVersions)
            .arg(stats.batches));

    if (observations.empty()) {
        latestValue_->setText("—");
        latestCaption_->setText(QStringLiteral("Наблюдений пока нет"));
        occupancyValue_->setText("—");
        occupancyCaption_->setText(
            QStringLiteral("Ёмкость: %1 авто").arg(formatInteger(capacity)));
        framesValue_->setText("0");
        framesCaption_->setText(
            QStringLiteral("Версия: %1").arg(QString::fromUtf8(versionName.c_str())));
        zoneTable_->setRowCount(0);
        miniChart_->clear();
        miniChart_->setPlaceholder(
            QStringLiteral("Нет данных. Обработайте фотографии или импортируйте occupancy.csv."));
        versionLabel_->setText(
            QStringLiteral("Активная версия детектора: %1 • история пуста")
                .arg(QString::fromUtf8(versionName.c_str())));
        const auto quality = Analytics::assessQuality(observations, settings,
                                                      stats.detectorVersions);
        for (const auto& issue : quality.issues) {
            addWarning(QString::fromUtf8((issue.title + ". " + issue.detail).c_str()),
                       QString::fromStdString(issue.severity));
        }
        addNote();
        return;
    }

    const FrameObservation& latest = observations.back();
    const double occupancy = Analytics::occupancyPercent(latest.total, capacity);
    latestValue_->setText(formatInteger(latest.total));
    latestCaption_->setText(QStringLiteral("%1 • %2")
                                .arg(QString::fromUtf8(formatDateTimeRu(latest.capturedEpoch).c_str()))
                                .arg(QString::fromStdString(latest.imageName)));
    occupancyValue_->setText(formatPercent(occupancy));
    occupancyCaption_->setText(QStringLiteral("Ёмкость: %1 авто (настраивается в app.yaml)")
                                   .arg(formatInteger(capacity)));
    framesValue_->setText(formatInteger(static_cast<double>(observations.size())));
    framesCaption_->setText(QStringLiteral("Активная версия: %1")
                                .arg(QString::fromUtf8(versionName.c_str())));

    // Zone table based on the latest frame.
    std::map<std::string, int> zoneCounts = latest.zoneCounts;
    for (const auto& [name, cap] : settings.capacity.zones) {
        (void)cap;
        if (zoneCounts.find(name) == zoneCounts.end()) {
            zoneCounts[name] = 0;
        }
    }
    int zoneSum = 0;
    for (const auto& [name, count] : zoneCounts) {
        (void)name;
        zoneSum += count;
    }
    zoneTable_->setRowCount(static_cast<int>(zoneCounts.size()));
    int row = 0;
    for (const auto& [name, count] : zoneCounts) {
        const auto capIt = settings.capacity.zones.find(name);
        const double zoneCapacity = capIt != settings.capacity.zones.end() ? capIt->second : 0.0;
        const double percentage = zoneCapacity > 0.0
                                      ? Analytics::occupancyPercent(count, zoneCapacity)
                                      : 0.0;
        const double share = zoneSum > 0 ? static_cast<double>(count) / zoneSum * 100.0 : 0.0;
        setCell(zoneTable_, row, 0, QString::fromStdString(name), true);
        setCell(zoneTable_, row, 1, QString::number(count), false, Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 2, zoneCapacity > 0.0 ? formatInteger(zoneCapacity) : "—", false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 3, zoneCapacity > 0.0 ? formatPercent(percentage) : "—", false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 4, formatPercent(share), false, Qt::AlignRight | Qt::AlignVCenter);
        ++row;
    }

    // Last 24 hours chart, resampled to 30-minute buckets for readability.
    const std::time_t from = latest.capturedEpoch - 24 * 3600;
    std::vector<FrameObservation> recent;
    for (auto it = observations.rbegin(); it != observations.rend(); ++it) {
        if (it->capturedEpoch < from) {
            break;
        }
        recent.push_back(*it);
    }
    std::reverse(recent.begin(), recent.end());
    const auto bins = Analytics::resampleBins(Analytics::buildBins(recent, 10), 30);
    QVector<QDateTime> times;
    QVector<double> values;
    for (const auto& bin : bins) {
        times.push_back(QDateTime::fromSecsSinceEpoch(bin.start));
        values.push_back(bin.total);
    }
    if (times.isEmpty()) {
        miniChart_->clear();
        miniChart_->setPlaceholder(QStringLiteral("За последние 24 часа данных нет"));
    } else {
        miniChart_->setPlaceholder(QStringLiteral("За последние 24 часа данных нет"));
        miniChart_->setTimeSeries(times, values);
    }

    // Quality summary and warnings.
    const auto quality = Analytics::assessQuality(observations, settings, stats.detectorVersions);
    versionLabel_->setText(
        QStringLiteral("Активная версия детектора: %1 • история: %2 — %3 • бинов: %4 из %5 "
                       "(покрытие %6) • полных дней: %7")
            .arg(QString::fromUtf8(versionName.c_str()))
            .arg(QString::fromUtf8(formatDateTimeRu(quality.first).c_str()))
            .arg(QString::fromUtf8(formatDateTimeRu(quality.last).c_str()))
            .arg(quality.actualBins)
            .arg(quality.expectedBins)
            .arg(formatPercent(quality.coveragePercent))
            .arg(quality.completeDays));
    for (const auto& issue : quality.issues) {
        addWarning(QString::fromUtf8((issue.title + ". " + issue.detail).c_str()),
                   QString::fromStdString(issue.severity));
    }
    addNote();
}

}  // namespace parking::ui
