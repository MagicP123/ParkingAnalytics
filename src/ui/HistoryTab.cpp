#include "parking/ui/MainWindow.hpp"
#include "parking/ui/Tabs.hpp"
#include "parking/ui/Widgets.hpp"

#include <QComboBox>
#include <QDateTimeEdit>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QVector>

#include "parking/Analytics.hpp"
#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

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

QString weekdayTitle(int dow) {
    QString name = QString::fromStdString(parking::weekdayNameRu(dow));
    if (!name.isEmpty()) {
        name[0] = name[0].toUpper();
    }
    return name;
}

}  // namespace

HistoryTab::HistoryTab(MainWindow* window) : QWidget(window), window_(window) {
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

    // Filters.
    auto* filterPanel = makeCard(content, "panel");
    auto* filterLayout = new QVBoxLayout(filterPanel);
    filterLayout->setContentsMargins(14, 12, 14, 12);
    filterLayout->setSpacing(8);
    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);

    auto addLabeled = [&](const QString& text, QWidget* widget) {
        auto* label = new QLabel(text, filterPanel);
        label->setObjectName("muted");
        filterRow->addWidget(label);
        filterRow->addWidget(widget);
    };

    presetCombo_ = new QComboBox(filterPanel);
    presetCombo_->addItems({QStringLiteral("Весь период"), QStringLiteral("Последние сутки"),
                            QStringLiteral("Последние 3 дня"), QStringLiteral("Последние 7 дней"),
                            QStringLiteral("Произвольный период")});
    addLabeled(QStringLiteral("Период:"), presetCombo_);

    fromEdit_ = new QDateTimeEdit(filterPanel);
    fromEdit_->setCalendarPopup(true);
    fromEdit_->setDisplayFormat("dd.MM.yyyy HH:mm");
    addLabeled(QStringLiteral("с"), fromEdit_);

    toEdit_ = new QDateTimeEdit(filterPanel);
    toEdit_->setCalendarPopup(true);
    toEdit_->setDisplayFormat("dd.MM.yyyy HH:mm");
    addLabeled(QStringLiteral("по"), toEdit_);

    zoneCombo_ = new QComboBox(filterPanel);
    addLabeled(QStringLiteral("Зона:"), zoneCombo_);

    versionCombo_ = new QComboBox(filterPanel);
    versionCombo_->setMinimumWidth(190);
    addLabeled(QStringLiteral("Версия детектора:"), versionCombo_);

    auto* applyButton = new QPushButton(QStringLiteral("Применить"), filterPanel);
    filterRow->addWidget(applyButton);
    filterRow->addStretch(1);
    filterLayout->addLayout(filterRow);

    infoLabel_ = makeMutedLabel(QString(), filterPanel);
    filterLayout->addWidget(infoLabel_);
    warningLabel_ = makeBanner(QString(), "warning", filterPanel);
    filterLayout->addWidget(warningLabel_);
    layout->addWidget(filterPanel);

    // Summary cards.
    auto* cardsLayout = new QHBoxLayout();
    cardsLayout->setSpacing(10);
    QLabel* captions[6] = {};
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Среднее"), meanValue_, captions[0]));
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Минимум"), minValue_, captions[1]));
    cardsLayout->addWidget(makeStatCard(content, QStringLiteral("Максимум"), maxValue_, captions[2]));
    cardsLayout->addWidget(
        makeStatCard(content, QStringLiteral("Средняя заполняемость"), occupancyValue_, captions[3]));
    cardsLayout->addWidget(
        makeStatCard(content, QStringLiteral("Пиковый час"), busiestHourValue_, captions[4]));
    cardsLayout->addWidget(
        makeStatCard(content, QStringLiteral("Пиковый день недели"), busiestDayValue_, captions[5]));
    layout->addLayout(cardsLayout);
    for (int i = 0; i < 6; ++i) {
        captions[i]->setText(i < 4 ? QStringLiteral("за выбранный период") : QStringLiteral("по среднему"));
    }

    // Charts.
    auto* countPanel = makeCard(content, "panel");
    auto* countLayout = new QVBoxLayout(countPanel);
    countLayout->setContentsMargins(10, 10, 10, 10);
    countChart_ = new LineChartWidget(countPanel);
    countChart_->setTitle(QStringLiteral("Количество автомобилей"));
    countChart_->setUnit(QStringLiteral("автомобилей"));
    countChart_->setMinimumHeight(250);
    countLayout->addWidget(countChart_);
    layout->addWidget(countPanel);

    auto* occupancyPanel = makeCard(content, "panel");
    auto* occupancyLayout = new QVBoxLayout(occupancyPanel);
    occupancyLayout->setContentsMargins(10, 10, 10, 10);
    occupancyChart_ = new LineChartWidget(occupancyPanel);
    occupancyChart_->setTitle(QStringLiteral("Заполняемость"));
    occupancyChart_->setUnit(QStringLiteral("%"));
    occupancyChart_->setMinimumHeight(220);
    occupancyLayout->addWidget(occupancyChart_);
    layout->addWidget(occupancyPanel);

    // Zones + hours.
    auto* zonesHoursLayout = new QHBoxLayout();
    zonesHoursLayout->setSpacing(14);

    auto* zonePanel = makeCard(content, "panel");
    auto* zoneLayout = new QVBoxLayout(zonePanel);
    zoneLayout->setContentsMargins(14, 12, 14, 14);
    zoneLayout->setSpacing(8);
    zoneLayout->addWidget(makeSectionTitle(QStringLiteral("Сравнение зон"), zonePanel));
    zoneTable_ = makeTable({QStringLiteral("Зона"), QStringLiteral("Среднее"), QStringLiteral("Максимум"),
                            QStringLiteral("Ёмкость"), QStringLiteral("Заполняемость"),
                            QStringLiteral("Доля")},
                           zonePanel);
    zoneTable_->setMinimumHeight(180);
    zoneLayout->addWidget(zoneTable_);
    zonesHoursLayout->addWidget(zonePanel, 1);

    auto* hourPanel = makeCard(content, "panel");
    auto* hourLayout = new QVBoxLayout(hourPanel);
    hourLayout->setContentsMargins(10, 10, 10, 10);
    hourChart_ = new BarChartWidget(hourPanel);
    hourChart_->setTitle(QStringLiteral("Среднее количество по часам суток"));
    hourChart_->setUnit(QStringLiteral("авто"));
    hourChart_->setMinimumHeight(240);
    hourLayout->addWidget(hourChart_);
    zonesHoursLayout->addWidget(hourPanel, 1);
    layout->addLayout(zonesHoursLayout);

    // Weekdays + comparison.
    auto* bottomLayout = new QHBoxLayout();
    bottomLayout->setSpacing(14);

    auto* weekdayPanel = makeCard(content, "panel");
    auto* weekdayLayout = new QVBoxLayout(weekdayPanel);
    weekdayLayout->setContentsMargins(14, 12, 14, 14);
    weekdayLayout->setSpacing(8);
    weekdayLayout->addWidget(makeSectionTitle(QStringLiteral("Статистика по дням недели"), weekdayPanel));
    weekdayTable_ = makeTable({QStringLiteral("День"), QStringLiteral("Среднее"), QStringLiteral("Минимум"),
                               QStringLiteral("Максимум"), QStringLiteral("Бинов")},
                              weekdayPanel);
    weekdayTable_->setMinimumHeight(190);
    weekdayLayout->addWidget(weekdayTable_);
    bottomLayout->addWidget(weekdayPanel, 1);

    auto* comparePanel = makeCard(content, "panel");
    auto* compareLayout = new QVBoxLayout(comparePanel);
    compareLayout->setContentsMargins(14, 12, 14, 14);
    compareLayout->setSpacing(8);
    compareLayout->addWidget(makeSectionTitle(QStringLiteral("Сравнение периодов"), comparePanel));

    auto* compareGrid = new QGridLayout();
    compareGrid->setHorizontalSpacing(8);
    compareGrid->setVerticalSpacing(6);
    auto* labelA = new QLabel(QStringLiteral("Период A:"), comparePanel);
    labelA->setObjectName("muted");
    compareGrid->addWidget(labelA, 0, 0, 1, 2);
    compareFromA_ = new QDateTimeEdit(comparePanel);
    compareFromA_->setCalendarPopup(true);
    compareFromA_->setDisplayFormat("dd.MM.yyyy HH:mm");
    compareToA_ = new QDateTimeEdit(comparePanel);
    compareToA_->setCalendarPopup(true);
    compareToA_->setDisplayFormat("dd.MM.yyyy HH:mm");
    compareGrid->addWidget(new QLabel(QStringLiteral("с"), comparePanel), 1, 0);
    compareGrid->addWidget(compareFromA_, 1, 1);
    compareGrid->addWidget(new QLabel(QStringLiteral("по"), comparePanel), 1, 2);
    compareGrid->addWidget(compareToA_, 1, 3);
    auto* labelB = new QLabel(QStringLiteral("Период B:"), comparePanel);
    labelB->setObjectName("muted");
    compareGrid->addWidget(labelB, 2, 0, 1, 2);
    compareFromB_ = new QDateTimeEdit(comparePanel);
    compareFromB_->setCalendarPopup(true);
    compareFromB_->setDisplayFormat("dd.MM.yyyy HH:mm");
    compareToB_ = new QDateTimeEdit(comparePanel);
    compareToB_->setCalendarPopup(true);
    compareToB_->setDisplayFormat("dd.MM.yyyy HH:mm");
    compareGrid->addWidget(new QLabel(QStringLiteral("с"), comparePanel), 3, 0);
    compareGrid->addWidget(compareFromB_, 3, 1);
    compareGrid->addWidget(new QLabel(QStringLiteral("по"), comparePanel), 3, 2);
    compareGrid->addWidget(compareToB_, 3, 3);
    compareGrid->setColumnStretch(1, 1);
    compareGrid->setColumnStretch(3, 1);
    compareLayout->addLayout(compareGrid);
    auto* compareButton = new QPushButton(QStringLiteral("Сравнить периоды"), comparePanel);
    compareLayout->addWidget(compareButton, 0, Qt::AlignLeft);
    compareResult_ = makeBanner(QStringLiteral("Выберите периоды и нажмите «Сравнить»."), "info",
                                comparePanel);
    compareLayout->addWidget(compareResult_);
    compareLayout->addStretch(1);
    bottomLayout->addWidget(comparePanel, 1);
    layout->addLayout(bottomLayout);
    layout->addStretch(1);

    presetCombo_->setAccessibleName("history.preset");
    fromEdit_->setAccessibleName("history.from");
    toEdit_->setAccessibleName("history.to");
    zoneCombo_->setAccessibleName("history.zone");
    versionCombo_->setAccessibleName("history.version");
    infoLabel_->setAccessibleName("history.info");
    warningLabel_->setAccessibleName("history.warning");
    meanValue_->setAccessibleName("history.mean");
    minValue_->setAccessibleName("history.min");
    maxValue_->setAccessibleName("history.max");
    occupancyValue_->setAccessibleName("history.occupancy");
    busiestHourValue_->setAccessibleName("history.busiestHour");
    busiestDayValue_->setAccessibleName("history.busiestDay");
    countChart_->setObjectName("history.countChart");
    occupancyChart_->setObjectName("history.occupancyChart");
    hourChart_->setObjectName("history.hourChart");
    zoneTable_->setObjectName("history.zoneTable");
    weekdayTable_->setObjectName("history.weekdayTable");
    compareFromA_->setAccessibleName("history.compareFromA");
    compareToA_->setAccessibleName("history.compareToA");
    compareFromB_->setAccessibleName("history.compareFromB");
    compareToB_->setAccessibleName("history.compareToB");
    compareButton->setAccessibleName("history.compareButton");
    compareResult_->setAccessibleName("history.compareResult");

    QObject::connect(presetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                     [this](int) { applyPreset(); });
    QObject::connect(applyButton, &QPushButton::clicked, this, [this]() { applyPeriod(); });
    QObject::connect(zoneCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                     [this](int) {
                         if (!updating_) {
                             applyPeriod();
                         }
                     });
    QObject::connect(versionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                     [this](int) { switchVersion(); });
    QObject::connect(compareButton, &QPushButton::clicked, this, [this]() { comparePeriods(); });
    fromEdit_->setProperty("initialized", false);
    compareFromA_->setProperty("initialized", false);
}

void HistoryTab::refresh() {
    updating_ = true;

    // Populate version list.
    const auto versions = window_->detectorVersions();
    versionCombo_->clear();
    int activeIndex = -1;
    for (const auto& version : versions) {
        const QString label = QStringLiteral("%1 — %2")
                                  .arg(QString::fromStdString(version.name))
                                  .arg(QString::fromUtf8(version.createdAt.c_str()).left(10));
        versionCombo_->addItem(label, version.id);
        if (version.id == window_->activeVersionId()) {
            activeIndex = versionCombo_->count() - 1;
        }
    }
    if (activeIndex >= 0) {
        versionCombo_->setCurrentIndex(activeIndex);
    }
    versionCombo_->setEnabled(!versions.empty());

    // Populate zone list preserving the current selection.
    const QString previousZone = zoneCombo_->currentData().toString();
    zoneCombo_->clear();
    zoneCombo_->addItem(QStringLiteral("Вся парковка"), QString());
    for (const QString& zone : window_->availableZones()) {
        zoneCombo_->addItem(zone, zone);
    }
    const int zoneIndex = zoneCombo_->findData(previousZone);
    zoneCombo_->setCurrentIndex(zoneIndex >= 0 ? zoneIndex : 0);

    observations_ = window_->activeObservations();
    dataFirst_ = 0;
    dataLast_ = 0;
    if (!observations_.empty()) {
        std::sort(observations_.begin(), observations_.end(),
                  [](const FrameObservation& a, const FrameObservation& b) {
                      return a.capturedEpoch < b.capturedEpoch;
                  });
        dataFirst_ = observations_.front().capturedEpoch;
        dataLast_ = observations_.back().capturedEpoch;
    }

    if (observations_.empty()) {
        infoLabel_->setText(QStringLiteral("В активной версии детектора нет наблюдений. "
                                           "Обработайте фотографии или импортируйте occupancy.csv."));
        warningLabel_->setVisible(false);
        const auto quality = Analytics::assessQuality(
            observations_, window_->settings(), static_cast<int>(versions.size()));
        warningLabel_->setVisible(true);
        warningLabel_->setText(QString::fromUtf8(quality.issues.front().detail.c_str()));
        styleBanner(warningLabel_, "warning");
        meanValue_->setText("—");
        minValue_->setText("—");
        maxValue_->setText("—");
        occupancyValue_->setText("—");
        busiestHourValue_->setText("—");
        busiestDayValue_->setText("—");
        countChart_->clear();
        countChart_->setPlaceholder(QStringLiteral("Нет данных за выбранный период"));
        occupancyChart_->clear();
        occupancyChart_->setPlaceholder(QStringLiteral("Нет данных за выбранный период"));
        hourChart_->clear();
        hourChart_->setPlaceholder(QStringLiteral("Нет данных за выбранный период"));
        zoneTable_->clearSpans();
        zoneTable_->setRowCount(0);
        weekdayTable_->clearSpans();
        weekdayTable_->setRowCount(0);
        compareResult_->setText(QStringLiteral("Недостаточно данных для сравнения периодов."));
        styleBanner(compareResult_, "info");
        updating_ = false;
        return;
    }

    // Reset the period to the full history when the tab is refreshed for a new version.
    if (!fromEdit_->property("initialized").toBool()) {
        fromEdit_->setDateTime(QDateTime::fromSecsSinceEpoch(dataFirst_));
        toEdit_->setDateTime(QDateTime::fromSecsSinceEpoch(dataLast_));
        fromEdit_->setProperty("initialized", true);
        compareFromA_->setProperty("initialized", false);
        presetCombo_->setCurrentIndex(0);
    }
    updating_ = false;
    applyPeriod();
}

void HistoryTab::applyPreset() {
    if (updating_ || dataLast_ == 0) {
        return;
    }
    const int index = presetCombo_->currentIndex();
    if (index == 4) {
        return;  // custom period: user edits dates directly
    }
    updating_ = true;
    std::time_t from = dataFirst_;
    std::time_t to = dataLast_;
    if (index == 1) {
        from = std::max(dataFirst_, dataLast_ - 86400);
    } else if (index == 2) {
        from = std::max(dataFirst_, dataLast_ - 3 * 86400);
    } else if (index == 3) {
        from = std::max(dataFirst_, dataLast_ - 7 * 86400);
    }
    fromEdit_->setDateTime(QDateTime::fromSecsSinceEpoch(from));
    toEdit_->setDateTime(QDateTime::fromSecsSinceEpoch(to));
    fromEdit_->setProperty("initialized", true);
    compareFromA_->setProperty("initialized", false);
    updating_ = false;
    applyPeriod();
}

void HistoryTab::applyPeriod() {
    if (updating_) {
        return;
    }
    const auto& settings = window_->settings();
    if (observations_.empty()) {
        return;
    }
    const std::time_t from = static_cast<std::time_t>(fromEdit_->dateTime().toSecsSinceEpoch());
    const std::time_t to = static_cast<std::time_t>(toEdit_->dateTime().toSecsSinceEpoch());
    if (from > to) {
        warningLabel_->setVisible(true);
        warningLabel_->setText(QStringLiteral("Начало периода позже окончания. Исправьте даты."));
        styleBanner(warningLabel_, "warning");
        return;
    }
    const std::string zone = zoneCombo_->currentData().toString().toStdString();
    const int binMinutes = std::max(1, settings.forecast.binMinutes);

    std::vector<FrameObservation> filtered;
    for (const auto& observation : observations_) {
        if (observation.capturedEpoch >= from && observation.capturedEpoch <= to) {
            filtered.push_back(observation);
        }
    }
    double capacity = settings.capacity.total;
    if (!zone.empty()) {
        const auto found = settings.capacity.zones.find(zone);
        capacity = found != settings.capacity.zones.end() ? found->second : settings.capacity.total;
    }
    capacity = std::max(1.0, capacity);

    const auto bins = Analytics::buildBins(filtered, binMinutes, zone);
    const SummaryStats summary = Analytics::summarize(bins, capacity);
    if (summary.bins == 0) {
        meanValue_->setText("—");
        minValue_->setText("—");
        maxValue_->setText("—");
        occupancyValue_->setText("—");
        busiestHourValue_->setText("—");
        busiestDayValue_->setText("—");
    } else {
        meanValue_->setText(formatCount(summary.mean));
        minValue_->setText(formatCount(summary.minimum));
        maxValue_->setText(formatCount(summary.maximum));
        occupancyValue_->setText(formatPercent(summary.occupancyPercent));
        busiestHourValue_->setText(summary.busiestHour >= 0
                                       ? QStringLiteral("%1").arg(summary.busiestHour, 2, 10, QLatin1Char('0')) +
                                             QStringLiteral(":00")
                                       : QStringLiteral("—"));
        busiestDayValue_->setText(summary.busiestWeekday >= 0
                                      ? weekdayTitle(summary.busiestWeekday)
                                      : QStringLiteral("—"));
    }

    // Chart resolution depends on the selected span.
    const std::time_t span = std::max<std::time_t>(0, to - from);
    int bucketMinutes = binMinutes;
    if (span > 16 * 86400) {
        bucketMinutes = 24 * 60;
    } else if (span > 2 * 86400) {
        bucketMinutes = 60;
    }
    const auto plotted = Analytics::resampleBins(bins, bucketMinutes);
    QVector<QDateTime> times;
    QVector<double> countValues;
    QVector<double> occupancyValues;
    for (const auto& bin : plotted) {
        times.push_back(QDateTime::fromSecsSinceEpoch(bin.start));
        countValues.push_back(bin.value);
        occupancyValues.push_back(Analytics::occupancyPercent(bin.value, capacity));
    }
    if (times.isEmpty()) {
        countChart_->clear();
        countChart_->setPlaceholder(QStringLiteral("За выбранный период данных нет"));
        occupancyChart_->clear();
        occupancyChart_->setPlaceholder(QStringLiteral("За выбранный период данных нет"));
    } else {
        countChart_->setPlaceholder(QStringLiteral("За выбранный период данных нет"));
        occupancyChart_->setPlaceholder(QStringLiteral("За выбранный период данных нет"));
        countChart_->setTimeSeries(times, countValues);
        occupancyChart_->setTimeSeries(times, occupancyValues);
    }

    fillZoneTable(filtered);
    fillHourChart(bins);
    fillWeekdayTable(bins);

    // Info line and quality warnings for the filtered data.
    const QString zoneLabel = zone.empty() ? QStringLiteral("вся парковка")
                                           : QString::fromStdString(zone);
    const std::time_t lastBin = plotted.empty() ? to : plotted.back().start;
    (void)lastBin;
    infoLabel_->setText(
        QStringLiteral("Период: %1 — %2 • зона: %3 • кадров: %4 • бинов: %5 • шаг графика: %6 мин • "
                       "версия: %7")
            .arg(QString::fromUtf8(formatDateTimeRu(from).c_str()))
            .arg(QString::fromUtf8(formatDateTimeRu(to).c_str()))
            .arg(zoneLabel)
            .arg(filtered.size())
            .arg(bins.size())
            .arg(bucketMinutes)
            .arg(QString::fromStdString(window_->activeVersionName())));

    const auto quality = Analytics::assessQuality(
        filtered, settings, static_cast<int>(window_->detectorVersions().size()));
    QStringList lines;
    bool hasCritical = false;
    bool hasWarning = false;
    for (const auto& issue : quality.issues) {
        if (issue.code == "ok") {
            continue;
        }
        lines << QStringLiteral("• %1: %2")
                     .arg(QString::fromStdString(issue.title))
                     .arg(QString::fromStdString(issue.detail));
        if (issue.severity == "critical") {
            hasCritical = true;
        } else if (issue.severity == "warning") {
            hasWarning = true;
        }
    }
    if (lines.isEmpty()) {
        warningLabel_->setText(QStringLiteral("Существенных пропусков и проблем качества "
                                              "в выбранном периоде не обнаружено."));
        styleBanner(warningLabel_, "ok");
        warningLabel_->setVisible(true);
    } else {
        warningLabel_->setText(lines.join('\n'));
        styleBanner(warningLabel_, hasCritical ? "critical" : (hasWarning ? "warning" : "info"));
        warningLabel_->setVisible(true);
    }

    // Default comparison periods: the selected window against the preceding
    // equal-length window; when the full history is selected, compare the
    // earlier and later halves instead of an almost empty preceding window.
    if (!compareFromA_->property("initialized").toBool()) {
        if (from > dataFirst_) {
            const std::time_t length = std::max<std::time_t>(600, to - from);
            const std::time_t bTo = from - 1;
            const std::time_t bFrom = std::max(dataFirst_, bTo - length + 1);
            compareFromA_->setDateTime(QDateTime::fromSecsSinceEpoch(from));
            compareToA_->setDateTime(QDateTime::fromSecsSinceEpoch(to));
            compareFromB_->setDateTime(QDateTime::fromSecsSinceEpoch(bFrom));
            compareToB_->setDateTime(QDateTime::fromSecsSinceEpoch(bTo));
        } else {
            const std::time_t middle = from + (to - from) / 2;
            compareFromA_->setDateTime(QDateTime::fromSecsSinceEpoch(from));
            compareToA_->setDateTime(QDateTime::fromSecsSinceEpoch(middle));
            compareFromB_->setDateTime(QDateTime::fromSecsSinceEpoch(std::min(to, middle + 1)));
            compareToB_->setDateTime(QDateTime::fromSecsSinceEpoch(to));
        }
        compareFromA_->setProperty("initialized", true);
        compareResult_->setText(QStringLiteral("Выберите периоды и нажмите «Сравнить»."));
        styleBanner(compareResult_, "info");
    }
    for (auto* edit : {compareFromA_, compareToA_, compareFromB_, compareToB_}) {
        edit->setMinimumDateTime(QDateTime::fromSecsSinceEpoch(dataFirst_));
        edit->setMaximumDateTime(QDateTime::fromSecsSinceEpoch(dataLast_));
    }
}

void HistoryTab::fillZoneTable(const std::vector<FrameObservation>& observations) {
    const auto& settings = window_->settings();
    const auto zones = Analytics::zoneStats(observations, settings,
                                            std::max(1, settings.forecast.binMinutes));
    zoneTable_->clearSpans();
    zoneTable_->setRowCount(static_cast<int>(zones.size()));
    int row = 0;
    for (const auto& zone : zones) {
        setCell(zoneTable_, row, 0, QString::fromStdString(zone.name), true);
        setCell(zoneTable_, row, 1, formatCount(zone.mean), false, Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 2, formatCount(zone.maximum), false, Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 3, zone.capacity > 0.0 ? formatInteger(zone.capacity) : "—", false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 4, zone.capacity > 0.0 ? formatPercent(zone.occupancyPercent) : "—",
                false, Qt::AlignRight | Qt::AlignVCenter);
        setCell(zoneTable_, row, 5, formatPercent(zone.sharePercent), false,
                Qt::AlignRight | Qt::AlignVCenter);
        ++row;
    }
    if (zones.empty()) {
        zoneTable_->setRowCount(1);
        zoneTable_->setSpan(0, 0, 1, 6);
        setCell(zoneTable_, 0, 0, QStringLiteral("Нет данных по зонам за выбранный период"));
    }
}

void HistoryTab::fillHourChart(const std::vector<Bin>& bins) {
    const auto hours = Analytics::byHour(bins);
    QStringList labels;
    QVector<double> values;
    for (const auto& point : hours) {
        labels << QStringLiteral("%1").arg(point.hour, 2, 10, QLatin1Char('0'));
        values.push_back(point.mean);
    }
    if (labels.isEmpty()) {
        hourChart_->clear();
        hourChart_->setPlaceholder(QStringLiteral("Нет данных за выбранный период"));
    } else {
        hourChart_->setBars(labels, values);
    }
}

void HistoryTab::fillWeekdayTable(const std::vector<Bin>& bins) {
    const auto weekdays = Analytics::byWeekday(bins);
    std::map<int, WeekdayPoint> byDay;
    for (const auto& point : weekdays) {
        byDay[point.dayOfWeek] = point;
    }
    // Order Monday..Sunday; missing days stay visible as "нет данных".
    const int order[7] = {1, 2, 3, 4, 5, 6, 0};
    weekdayTable_->clearSpans();
    weekdayTable_->setRowCount(7);
    for (int row = 0; row < 7; ++row) {
        const int day = order[row];
        const auto found = byDay.find(day);
        setCell(weekdayTable_, row, 0, weekdayTitle(day), true);
        if (found == byDay.end()) {
            setCell(weekdayTable_, row, 1, QStringLiteral("нет данных"));
            setCell(weekdayTable_, row, 2, QStringLiteral("—"), false,
                    Qt::AlignRight | Qt::AlignVCenter);
            setCell(weekdayTable_, row, 3, QStringLiteral("—"), false,
                    Qt::AlignRight | Qt::AlignVCenter);
            setCell(weekdayTable_, row, 4, QStringLiteral("0"), false,
                    Qt::AlignRight | Qt::AlignVCenter);
            continue;
        }
        const auto& point = found->second;
        setCell(weekdayTable_, row, 1, formatCount(point.mean), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekdayTable_, row, 2, formatCount(point.minimum), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekdayTable_, row, 3, formatCount(point.maximum), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekdayTable_, row, 4, QString::number(point.bins), false,
                Qt::AlignRight | Qt::AlignVCenter);
    }
}

void HistoryTab::comparePeriods() {
    if (observations_.empty()) {
        return;
    }
    const auto& settings = window_->settings();
    const std::time_t fromA = static_cast<std::time_t>(compareFromA_->dateTime().toSecsSinceEpoch());
    const std::time_t toA = static_cast<std::time_t>(compareToA_->dateTime().toSecsSinceEpoch());
    const std::time_t fromB = static_cast<std::time_t>(compareFromB_->dateTime().toSecsSinceEpoch());
    const std::time_t toB = static_cast<std::time_t>(compareToB_->dateTime().toSecsSinceEpoch());
    if (fromA > toA || fromB > toB) {
        compareResult_->setText(QStringLiteral("В одном из периодов начало позже окончания."));
        styleBanner(compareResult_, "warning");
        return;
    }
    const std::string zone = zoneCombo_->currentData().toString().toStdString();
    const auto comparison =
        Analytics::comparePeriods(observations_, fromA, toA, fromB, toB, settings, zone);
    if (comparison.first.summary.bins == 0 || comparison.second.summary.bins == 0) {
        compareResult_->setText(
            QStringLiteral("В периоде A: %1 бинов, в периоде B: %2 бинов. Для сравнения нужны данные "
                           "в обоих периодах.")
                .arg(comparison.first.summary.bins)
                .arg(comparison.second.summary.bins));
        styleBanner(compareResult_, "warning");
        return;
    }
    const QString meanSign = comparison.meanDelta >= 0 ? "+" : "";
    const QString percentSign = comparison.percentDelta >= 0 ? "+" : "";
    compareResult_->setText(
        QStringLiteral("Период A: среднее %1 авто (%2; бинов: %3).\n"
                       "Период B: среднее %4 авто (%5; бинов: %6).\n"
                       "Разница B − A: %7%8 авто (%9%10).")
            .arg(formatCount(comparison.first.summary.mean))
            .arg(formatPercent(comparison.first.summary.occupancyPercent))
            .arg(comparison.first.summary.bins)
            .arg(formatCount(comparison.second.summary.mean))
            .arg(formatPercent(comparison.second.summary.occupancyPercent))
            .arg(comparison.second.summary.bins)
            .arg(meanSign)
            .arg(formatCount(comparison.meanDelta))
            .arg(percentSign)
            .arg(formatCount(comparison.percentDelta)));
    styleBanner(compareResult_, "info");
}

void HistoryTab::switchVersion() {
    if (updating_) {
        return;
    }
    const int id = versionCombo_->currentData().toInt();
    if (id <= 0 || id == window_->activeVersionId()) {
        return;
    }
    fromEdit_->setProperty("initialized", false);
    compareFromA_->setProperty("initialized", false);
    window_->setActiveVersion(id);
}

}  // namespace parking::ui
