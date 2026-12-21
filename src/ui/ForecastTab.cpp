#include "parking/ui/MainWindow.hpp"
#include "parking/ui/Tabs.hpp"
#include "parking/ui/Widgets.hpp"

#include <QComboBox>
#include <QDateTimeEdit>
#include <QDateEdit>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QVector>

#include "parking/Analytics.hpp"
#include "parking/Forecast.hpp"
#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace parking::ui {
namespace {

QString weekdayTitle(int dow) {
    QString name = QString::fromStdString(parking::weekdayNameRu(dow));
    if (!name.isEmpty()) {
        name[0] = name[0].toUpper();
    }
    return name;
}

QString dateText(std::time_t value) {
    return QString::fromUtf8(parking::formatDate(value).c_str());
}

QString dateTimeText(std::time_t value) {
    return QString::fromUtf8(parking::formatDateTimeRu(value).c_str());
}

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

int methodOrder(const std::string& method) {
    if (method == "persistence") return 0;
    if (method == "ma") return 1;
    if (method == "ses") return 2;
    if (method == "seasonal_naive") return 3;
    if (method == "sarima") return 4;
    if (method == "profile") return 5;
    return 6;
}

double capacityFor(const AppSettings& settings, const std::string& zone) {
    if (zone.empty()) {
        return std::max(1.0, settings.capacity.total);
    }
    const auto found = settings.capacity.zones.find(zone);
    if (found != settings.capacity.zones.end()) {
        return std::max(1.0, found->second);
    }
    return std::max(1.0, settings.capacity.total);
}

}  // namespace

ForecastTab::ForecastTab(MainWindow* window) : QWidget(window), window_(window) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(4, 8, 4, 8);
    outer->setSpacing(12);

    // Info panel stays visible above the mode tabs.
    auto* infoPanel = makeCard(this, "panel");
    auto* infoLayout = new QVBoxLayout(infoPanel);
    infoLayout->setContentsMargins(16, 12, 16, 12);
    infoLayout->setSpacing(8);
    infoLayout->addWidget(makeSectionTitle(QStringLiteral("Прогнозирование загруженности"),
                                           infoPanel));
    infoLabel_ = makeMutedLabel(QString(), infoPanel);
    infoLayout->addWidget(infoLabel_);
    auto* detectorNote = makeBanner(
        QString::fromUtf8(window_->settings().quality.detectorNote.c_str()), "warning", infoPanel);
    infoLayout->addWidget(detectorNote);
    outer->addWidget(infoPanel);

    auto* modes = new QTabWidget(this);
    modes->setDocumentMode(true);
    outer->addWidget(modes, 1);

    // ------------------------------------------------------------------
    // Mode B: point forecast.
    // ------------------------------------------------------------------
    auto* pointScroll = new QScrollArea(modes);
    pointScroll->setWidgetResizable(true);
    pointScroll->setFrameShape(QFrame::NoFrame);
    auto* pointPage = new QWidget(pointScroll);
    pointPage->setObjectName("appRoot");
    pointScroll->setWidget(pointPage);
    auto* pointLayout = new QVBoxLayout(pointPage);
    pointLayout->setContentsMargins(4, 10, 4, 8);
    pointLayout->setSpacing(12);

    auto* pointControlsPanel = makeCard(pointPage, "panel");
    auto* pointControls = new QHBoxLayout(pointControlsPanel);
    pointControls->setContentsMargins(16, 12, 16, 12);
    pointControls->setSpacing(8);
    pointControls->addWidget(new QLabel(QStringLiteral("Дата и время:"), pointControlsPanel));
    pointTimeEdit_ = new QDateTimeEdit(pointControlsPanel);
    pointTimeEdit_->setCalendarPopup(true);
    pointTimeEdit_->setDisplayFormat("dd.MM.yyyy HH:mm");
    pointTimeEdit_->setMinimumWidth(165);
    pointControls->addWidget(pointTimeEdit_);
    pointControls->addSpacing(10);
    pointControls->addWidget(new QLabel(QStringLiteral("Зона:"), pointControlsPanel));
    pointZoneCombo_ = new QComboBox(pointControlsPanel);
    pointZoneCombo_->setMinimumWidth(170);
    pointControls->addWidget(pointZoneCombo_);
    pointControls->addStretch(1);
    pointButton_ = new QPushButton(QStringLiteral("Построить прогноз"), pointControlsPanel);
    pointControls->addWidget(pointButton_);
    pointLayout->addWidget(pointControlsPanel);

    auto* pointResultPanel = makeCard(pointPage, "panel");
    auto* pointResultLayout = new QVBoxLayout(pointResultPanel);
    pointResultLayout->setContentsMargins(16, 12, 16, 14);
    pointResultLayout->setSpacing(10);
    auto* pointTop = new QHBoxLayout();
    pointTop->setSpacing(16);
    auto* pointValueColumn = new QVBoxLayout();
    pointValueColumn->setSpacing(4);
    pointValueLabel_ = new QLabel(QStringLiteral("—"), pointResultPanel);
    pointValueLabel_->setObjectName("resultValue");
    pointValueColumn->addWidget(pointValueLabel_);
    pointMetaLabel_ = new QLabel(QStringLiteral("Выберите будущие дату, время и зону."),
                                 pointResultPanel);
    pointMetaLabel_->setObjectName("resultCaption");
    pointMetaLabel_->setWordWrap(true);
    pointValueColumn->addWidget(pointMetaLabel_);
    pointBoundsLabel_ = new QLabel(QString(), pointResultPanel);
    pointBoundsLabel_->setObjectName("resultCaption");
    pointBoundsLabel_->setWordWrap(true);
    pointValueColumn->addWidget(pointBoundsLabel_);
    pointMethodLabel_ = new QLabel(QString(), pointResultPanel);
    pointMethodLabel_->setObjectName("resultCaption");
    pointMethodLabel_->setWordWrap(true);
    pointValueColumn->addWidget(pointMethodLabel_);
    pointTop->addLayout(pointValueColumn, 1);

    pointZoneTable_ = makeTable({QStringLiteral("Зона"), QStringLiteral("Прогноз, авто"),
                                 QStringLiteral("Заполняемость")},
                                pointResultPanel);
    pointZoneTable_->setMinimumWidth(360);
    pointZoneTable_->setMaximumHeight(170);
    pointTop->addWidget(pointZoneTable_, 0);
    pointResultLayout->addLayout(pointTop);
    pointStatusLabel_ = makeBanner(QStringLiteral("Прогноз ещё не построен."), "info",
                                   pointResultPanel);
    pointResultLayout->addWidget(pointStatusLabel_);
    pointWarningsContainer_ = new QWidget(pointResultPanel);
    pointWarningsLayout_ = new QVBoxLayout(pointWarningsContainer_);
    pointWarningsLayout_->setContentsMargins(0, 0, 0, 0);
    pointWarningsLayout_->setSpacing(6);
    pointResultLayout->addWidget(pointWarningsContainer_);
    pointLayout->addWidget(pointResultPanel);

    auto* pointScoresPanel = makeCard(pointPage, "panel");
    auto* pointScoresLayout = new QVBoxLayout(pointScoresPanel);
    pointScoresLayout->setContentsMargins(16, 12, 16, 14);
    pointScoresLayout->setSpacing(8);
    pointScoresLayout->addWidget(makeSectionTitle(
        QStringLiteral("Сравнение методов на историческом backtest (rolling-origin, без утечек)"),
        pointScoresPanel));
    pointScoresTable_ = makeTable({QStringLiteral("Метод"), QStringLiteral("Горизонт"),
                                   QStringLiteral("MAE, авто"), QStringLiteral("RMSE, авто"),
                                   QStringLiteral("MAPE"), QStringLiteral("sMAPE"),
                                   QStringLiteral("Проверок")},
                                  pointScoresPanel);
    pointScoresTable_->setMinimumHeight(230);
    pointScoresLayout->addWidget(pointScoresTable_);
    pointScoresLayout->addWidget(makeMutedLabel(
        QStringLiteral("Метрики считаются по последнему непрерывному сегменту; через разрывы "
                       "прогноз не строится. Лучший MAE на горизонте выделен жирным."),
        pointScoresPanel));
    pointLayout->addWidget(pointScoresPanel);
    pointLayout->addStretch(1);

    // ------------------------------------------------------------------
    // Mode C: 7-day forecast.
    // ------------------------------------------------------------------
    auto* weekScroll = new QScrollArea(modes);
    weekScroll->setWidgetResizable(true);
    weekScroll->setFrameShape(QFrame::NoFrame);
    auto* weekPage = new QWidget(weekScroll);
    weekPage->setObjectName("appRoot");
    weekScroll->setWidget(weekPage);
    auto* weekLayout = new QVBoxLayout(weekPage);
    weekLayout->setContentsMargins(4, 10, 4, 8);
    weekLayout->setSpacing(12);

    auto* weekControlsPanel = makeCard(weekPage, "panel");
    auto* weekControls = new QHBoxLayout(weekControlsPanel);
    weekControls->setContentsMargins(16, 12, 16, 12);
    weekControls->setSpacing(8);
    weekControls->addWidget(new QLabel(QStringLiteral("Дата начала (7 календарных дней):"),
                                       weekControlsPanel));
    weekDateEdit_ = new QDateEdit(weekControlsPanel);
    weekDateEdit_->setCalendarPopup(true);
    weekDateEdit_->setDisplayFormat("dd.MM.yyyy");
    weekControls->addWidget(weekDateEdit_);
    weekControls->addSpacing(10);
    weekControls->addWidget(new QLabel(QStringLiteral("Зона:"), weekControlsPanel));
    weekZoneCombo_ = new QComboBox(weekControlsPanel);
    weekZoneCombo_->setMinimumWidth(170);
    weekControls->addWidget(weekZoneCombo_);
    weekControls->addStretch(1);
    weekButton_ = new QPushButton(QStringLiteral("Построить недельный прогноз"), weekControlsPanel);
    weekControls->addWidget(weekButton_);
    weekLayout->addWidget(weekControlsPanel);

    auto* weekSummaryPanel = makeCard(weekPage, "panel");
    auto* weekSummaryLayout = new QVBoxLayout(weekSummaryPanel);
    weekSummaryLayout->setContentsMargins(16, 12, 16, 14);
    weekSummaryLayout->setSpacing(6);
    weekSummaryLabel_ = new QLabel(QStringLiteral("—"), weekSummaryPanel);
    weekSummaryLabel_->setObjectName("resultValue");
    weekSummaryLabel_->setWordWrap(true);
    weekSummaryLayout->addWidget(weekSummaryLabel_);
    weekMetaLabel_ = new QLabel(QStringLiteral("Нажмите «Построить недельный прогноз»."),
                                weekSummaryPanel);
    weekMetaLabel_->setObjectName("resultCaption");
    weekMetaLabel_->setWordWrap(true);
    weekSummaryLayout->addWidget(weekMetaLabel_);
    weekBestLabel_ = makeBanner(QStringLiteral("Недельный прогноз ещё не построен."), "info",
                                weekSummaryPanel);
    weekSummaryLayout->addWidget(weekBestLabel_);
    weekWarningsContainer_ = new QWidget(weekSummaryPanel);
    weekWarningsLayout_ = new QVBoxLayout(weekWarningsContainer_);
    weekWarningsLayout_->setContentsMargins(0, 0, 0, 0);
    weekWarningsLayout_->setSpacing(6);
    weekSummaryLayout->addWidget(weekWarningsContainer_);
    weekLayout->addWidget(weekSummaryPanel);

    auto* weekChartPanel = makeCard(weekPage, "panel");
    auto* weekChartLayout = new QVBoxLayout(weekChartPanel);
    weekChartLayout->setContentsMargins(10, 10, 10, 10);
    weekChart_ = new LineChartWidget(weekChartPanel);
    weekChart_->setTitle(QStringLiteral("Прогноз среднего количества по дням"));
    weekChart_->setUnit(QStringLiteral("авто/день"));
    weekChart_->setPlaceholder(QStringLiteral("Постройте недельный прогноз"));
    weekChart_->setMinimumHeight(260);
    weekChartLayout->addWidget(weekChart_);
    weekLayout->addWidget(weekChartPanel);

    auto* weekTablePanel = makeCard(weekPage, "panel");
    auto* weekTableLayout = new QVBoxLayout(weekTablePanel);
    weekTableLayout->setContentsMargins(16, 12, 16, 14);
    weekTableLayout->setSpacing(8);
    weekTableLayout->addWidget(makeSectionTitle(QStringLiteral("Прогноз по дням"), weekTablePanel));
    weekTable_ = makeTable({QStringLiteral("Дата"), QStringLiteral("День"), QStringLiteral("Среднее, авто"),
                            QStringLiteral("Макс. за час"), QStringLiteral("Заполняемость"),
                            QStringLiteral("Интервал"), QStringLiteral("Надёжность"),
                            QStringLiteral("Зоны (среднее)")},
                           weekTablePanel);
    weekTable_->setMinimumHeight(240);
    weekTableLayout->addWidget(weekTable_);
    weekLayout->addWidget(weekTablePanel);

    auto* weekBottom = new QHBoxLayout();
    weekBottom->setSpacing(14);
    auto* weekZonePanel = makeCard(weekPage, "panel");
    auto* weekZoneLayout = new QVBoxLayout(weekZonePanel);
    weekZoneLayout->setContentsMargins(16, 12, 16, 14);
    weekZoneLayout->setSpacing(8);
    weekZoneLayout->addWidget(makeSectionTitle(QStringLiteral("Средние по зонам за неделю"),
                                               weekZonePanel));
    weekZoneTable_ = makeTable({QStringLiteral("Зона"), QStringLiteral("Среднее, авто"),
                                QStringLiteral("Ёмкость"), QStringLiteral("Заполняемость")},
                               weekZonePanel);
    weekZoneTable_->setMinimumHeight(190);
    weekZoneLayout->addWidget(weekZoneTable_);
    weekBottom->addWidget(weekZonePanel, 1);

    auto* weekScoresPanel = makeCard(weekPage, "panel");
    auto* weekScoresLayout = new QVBoxLayout(weekScoresPanel);
    weekScoresLayout->setContentsMargins(16, 12, 16, 14);
    weekScoresLayout->setSpacing(8);
    weekScoresLayout->addWidget(makeSectionTitle(QStringLiteral("Backtest методов (для справки)"),
                                                 weekScoresPanel));
    weekScoresTable_ = makeTable({QStringLiteral("Метод"), QStringLiteral("Горизонт"),
                                  QStringLiteral("MAE"), QStringLiteral("RMSE"),
                                  QStringLiteral("MAPE"), QStringLiteral("sMAPE"),
                                  QStringLiteral("Проверок")},
                                 weekScoresPanel);
    weekScoresTable_->setMinimumHeight(190);
    weekScoresLayout->addWidget(weekScoresTable_);
    weekBottom->addWidget(weekScoresPanel, 2);
    weekLayout->addLayout(weekBottom);

    for (QTableWidget* table : {pointScoresTable_, weekScoresTable_}) {
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(6, QHeaderView::ResizeToContents);
    }
    for (int column = 0; column < 7; ++column) {
        weekTable_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    weekTable_->horizontalHeader()->setSectionResizeMode(7, QHeaderView::Stretch);

    auto* detailPanel = makeCard(weekPage, "panel");
    auto* detailLayout = new QVBoxLayout(detailPanel);
    detailLayout->setContentsMargins(16, 12, 16, 14);
    detailLayout->setSpacing(8);
    auto* detailHeader = new QHBoxLayout();
    detailHeader->addWidget(makeSectionTitle(QStringLiteral("Детализация выбранного дня по часам"),
                                             detailPanel));
    detailHeader->addSpacing(12);
    weekDayCombo_ = new QComboBox(detailPanel);
    weekDayCombo_->setMinimumWidth(220);
    detailHeader->addWidget(weekDayCombo_);
    detailHeader->addStretch(1);
    detailLayout->addLayout(detailHeader);
    auto* detailRow = new QHBoxLayout();
    detailRow->setSpacing(12);
    weekHourChart_ = new BarChartWidget(detailPanel);
    weekHourChart_->setTitle(QStringLiteral("Среднее по часам выбранного дня"));
    weekHourChart_->setUnit(QStringLiteral("авто"));
    weekHourChart_->setPlaceholder(QStringLiteral("Постройте недельный прогноз"));
    weekHourChart_->setMinimumHeight(230);
    detailRow->addWidget(weekHourChart_, 1);
    weekHourTable_ = new QTableWidget(detailPanel);
    configureTable(weekHourTable_);
    weekHourTable_->setMinimumWidth(420);
    weekHourTable_->setMinimumHeight(230);
    detailRow->addWidget(weekHourTable_, 1);
    detailLayout->addLayout(detailRow);
    weekLayout->addWidget(detailPanel);
    weekLayout->addStretch(1);

    modes->addTab(pointScroll, QStringLiteral("Режим Б — точка на будущее время"));
    modes->addTab(weekScroll, QStringLiteral("Режим В — 7 календарных дней"));

    infoLabel_->setAccessibleName("forecast.info");
    pointTimeEdit_->setAccessibleName("forecast.point.time");
    pointZoneCombo_->setAccessibleName("forecast.point.zone");
    pointButton_->setAccessibleName("forecast.point.button");
    pointValueLabel_->setAccessibleName("forecast.point.value");
    pointMetaLabel_->setAccessibleName("forecast.point.meta");
    pointBoundsLabel_->setAccessibleName("forecast.point.bounds");
    pointMethodLabel_->setAccessibleName("forecast.point.method");
    pointStatusLabel_->setAccessibleName("forecast.point.status");
    pointZoneTable_->setObjectName("forecast.point.zones");
    pointScoresTable_->setObjectName("forecast.point.scores");
    pointWarningsContainer_->setObjectName("forecast.point.warnings");
    weekDateEdit_->setAccessibleName("forecast.week.date");
    weekZoneCombo_->setAccessibleName("forecast.week.zone");
    weekButton_->setAccessibleName("forecast.week.button");
    weekSummaryLabel_->setAccessibleName("forecast.week.summary");
    weekMetaLabel_->setAccessibleName("forecast.week.meta");
    weekBestLabel_->setAccessibleName("forecast.week.best");
    weekChart_->setObjectName("forecast.week.chart");
    weekTable_->setObjectName("forecast.week.table");
    weekZoneTable_->setObjectName("forecast.week.zones");
    weekScoresTable_->setObjectName("forecast.week.scores");
    weekDayCombo_->setAccessibleName("forecast.week.day");
    weekHourChart_->setObjectName("forecast.week.hourChart");
    weekHourTable_->setObjectName("forecast.week.hourTable");
    weekWarningsContainer_->setObjectName("forecast.week.warnings");

    QObject::connect(pointButton_, &QPushButton::clicked, this, [this]() { runPoint(); });
    QObject::connect(weekButton_, &QPushButton::clicked, this, [this]() { runWeek(); });
    QObject::connect(weekDayCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                     [this](int index) {
                         if (!updatingDayCombo_) {
                             fillWeekDetail(index);
                         }
                     });
}

void ForecastTab::refresh() {
    const auto observations = window_->activeObservations();
    const auto zones = window_->availableZones();
    for (QComboBox* combo : {pointZoneCombo_, weekZoneCombo_}) {
        const QString previous = combo->currentData().toString();
        combo->clear();
        combo->addItem(QStringLiteral("Вся парковка"), QString());
        for (const QString& zone : zones) {
            combo->addItem(zone, zone);
        }
        const int index = combo->findData(previous);
        combo->setCurrentIndex(index >= 0 ? index : 0);
    }

    const auto& settings = window_->settings();
    const QString versionName = QString::fromUtf8(window_->activeVersionName().c_str());
    if (observations.empty()) {
        infoLabel_->setText(QStringLiteral("В истории активной версии (%1) нет наблюдений. "
                                           "Обработайте фотографии или импортируйте occupancy.csv.")
                                .arg(versionName));
    } else {
        const std::time_t first = observations.front().capturedEpoch;
        const std::time_t last = observations.back().capturedEpoch;
        infoLabel_->setText(
            QStringLiteral("Активная версия: %1 • история: %2 — %3 • кадров: %4 • "
                           "бины: %5 мин • точечный прогноз до %6 сут • недельный — 7 дней от даты")
                .arg(versionName)
                .arg(dateTimeText(first))
                .arg(dateTimeText(last))
                .arg(observations.size())
                .arg(settings.forecast.binMinutes)
                .arg(settings.forecast.maxHorizonDays));
    }

    initialized_ = false;
    lastPoint_ = ForecastResult{};
    lastWeek_ = ForecastResult{};
    pointValueLabel_->setText(QStringLiteral("—"));
    pointMetaLabel_->setText(QStringLiteral("Выберите будущие дату, время и зону."));
    pointBoundsLabel_->clear();
    pointMethodLabel_->clear();
    pointStatusLabel_->setText(QStringLiteral("Прогноз ещё не построен."));
    styleBanner(pointStatusLabel_, "info");
    pointZoneTable_->setRowCount(0);
    pointScoresTable_->setRowCount(0);
    clearLayout(pointWarningsLayout_);
    weekSummaryLabel_->setText(QStringLiteral("—"));
    weekMetaLabel_->setText(QStringLiteral("Нажмите «Построить недельный прогноз»."));
    weekBestLabel_->setText(QStringLiteral("Недельный прогноз ещё не построен."));
    styleBanner(weekBestLabel_, "info");
    weekChart_->clear();
    weekTable_->setRowCount(0);
    weekZoneTable_->setRowCount(0);
    weekScoresTable_->setRowCount(0);
    clearLayout(weekWarningsLayout_);
    updatingDayCombo_ = true;
    weekDayCombo_->clear();
    updatingDayCombo_ = false;
    weekHourChart_->clear();
    weekHourTable_->setRowCount(0);
    weekHourTable_->setColumnCount(0);

    if (!observations.empty()) {
        const std::time_t defaultPoint = defaultPointTime();
        const std::time_t defaultDay = dayStart(observations.back().capturedEpoch) + 86400;
        updatingDayCombo_ = true;
        pointTimeEdit_->setDateTime(QDateTime::fromSecsSinceEpoch(defaultPoint));
        weekDateEdit_->setDate(QDateTime::fromSecsSinceEpoch(defaultDay).date());
        updatingDayCombo_ = false;
    } else {
        pointTimeEdit_->setDateTime(QDateTime::currentDateTime().addSecs(7200));
        weekDateEdit_->setDate(QDate::currentDate().addDays(1));
    }
}

std::time_t ForecastTab::defaultPointTime() const {
    const auto observations = window_->activeObservations();
    if (observations.empty()) {
        return now() + 7200;
    }
    return observations.back().capturedEpoch + 2 * 3600;
}

void ForecastTab::onShown() {
    if (initialized_) {
        return;
    }
    if (window_->database() == nullptr || window_->activeObservations().empty()) {
        return;
    }
    initialized_ = true;
    runPoint();
    runWeek();
}

std::string ForecastTab::selectedZone(QComboBox* combo) const {
    return combo->currentData().toString().toStdString();
}

void ForecastTab::fillScores(QTableWidget* table, const std::vector<ModelScore>& scores) {
    std::vector<ModelScore> sorted = scores;
    std::sort(sorted.begin(), sorted.end(), [](const ModelScore& a, const ModelScore& b) {
        if (a.horizonMinutes != b.horizonMinutes) {
            return a.horizonMinutes < b.horizonMinutes;
        }
        return methodOrder(a.method) < methodOrder(b.method);
    });
    table->clearContents();
    table->setRowCount(static_cast<int>(sorted.size()));
    std::map<int, double> bestByHorizon;
    for (const auto& score : sorted) {
        if (score.samples <= 0) {
            continue;
        }
        const auto found = bestByHorizon.find(score.horizonMinutes);
        if (found == bestByHorizon.end() || score.mae < found->second) {
            bestByHorizon[score.horizonMinutes] = score.mae;
        }
    }
    for (int row = 0; row < static_cast<int>(sorted.size()); ++row) {
        const auto& score = sorted[static_cast<std::size_t>(row)];
        const bool hasSamples = score.samples > 0;
        const bool best = hasSamples && bestByHorizon.count(score.horizonMinutes) > 0 &&
                          std::abs(score.mae - bestByHorizon[score.horizonMinutes]) < 1e-9;
        setCell(table, row, 0,
                QString::fromStdString(ForecastEngine::methodLabel(score.method)), best);
        setCell(table, row, 1, QStringLiteral("%1 мин").arg(score.horizonMinutes));
        setCell(table, row, 2, hasSamples ? formatCount(score.mae, 2) : QStringLiteral("—"),
                best, Qt::AlignRight | Qt::AlignVCenter);
        setCell(table, row, 3, hasSamples ? formatCount(score.rmse, 2) : QStringLiteral("—"), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(table, row, 4, hasSamples ? formatPercent(score.mape) : QStringLiteral("—"), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(table, row, 5, hasSamples ? formatPercent(score.smape) : QStringLiteral("—"), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(table, row, 6, QString::number(score.samples), false,
                Qt::AlignRight | Qt::AlignVCenter);
        if (best) {
            for (int column = 0; column < table->columnCount(); ++column) {
                if (QTableWidgetItem* item = table->item(row, column)) {
                    item->setForeground(QColor(22, 101, 52));
                }
            }
        }
    }
}

void ForecastTab::fillZoneForecast(QTableWidget* table, const ForecastResult& result) {
    table->clearContents();
    table->setRowCount(static_cast<int>(result.zoneValues.size()));
    int row = 0;
    for (const auto& [name, value] : result.zoneValues) {
        const auto found = result.zoneOccupancyPercent.find(name);
        const double percent = found == result.zoneOccupancyPercent.end() ? 0.0 : found->second;
        setCell(table, row, 0, QString::fromStdString(name), true);
        setCell(table, row, 1, formatCount(value), false, Qt::AlignRight | Qt::AlignVCenter);
        setCell(table, row, 2, formatPercent(percent), false, Qt::AlignRight | Qt::AlignVCenter);
        ++row;
    }
    if (result.zoneValues.empty()) {
        table->setRowCount(1);
        table->setSpan(0, 0, 1, 3);
        setCell(table, 0, 0, QStringLiteral("Нет данных по зонам"));
    }
}

void ForecastTab::fillWarnings(QVBoxLayout* layout, const QWidget* container,
                               const std::vector<std::string>& warnings,
                               const QString& qualityNote) {
    clearLayout(layout);
    layout->addWidget(makeBanner(QStringLiteral("Качество исходной статистики: %1").arg(qualityNote),
                                 "warning", const_cast<QWidget*>(container)));
    for (const auto& warning : warnings) {
        layout->addWidget(makeBanner(QString::fromUtf8(warning.c_str()), "warning",
                                     const_cast<QWidget*>(container)));
    }
    if (warnings.empty()) {
        layout->addWidget(makeBanner(
            QStringLiteral("Дополнительных предупреждений по выбранному прогнозу нет. "
                           "Помните, что счётчики получены детектором, а не эталонной разметкой."),
            "ok", const_cast<QWidget*>(container)));
    }
}

void ForecastTab::runPoint() {
    const auto observations = window_->activeObservations();
    const std::string zone = selectedZone(pointZoneCombo_);
    const std::time_t target =
        static_cast<std::time_t>(pointTimeEdit_->dateTime().toSecsSinceEpoch());
    if (window_->database() == nullptr || observations.empty()) {
        pointValueLabel_->setText("—");
        pointMetaLabel_->setText(QStringLiteral("Нет данных в истории активной версии."));
        pointStatusLabel_->setText(QStringLiteral("Обработайте фотографии или импортируйте историю."));
        styleBanner(pointStatusLabel_, "warning");
        return;
    }

    ForecastEngine engine(window_->settings());
    lastPoint_ = engine.forecastPoint(observations, zone, target);
    const auto& result = lastPoint_;
    fillScores(pointScoresTable_, result.scores);
    fillWarnings(pointWarningsLayout_, pointWarningsContainer_, result.warnings,
                 QString::fromUtf8(window_->settings().quality.detectorNote.c_str()));

    if (!result.ok) {
        pointValueLabel_->setText(QStringLiteral("—"));
        pointMetaLabel_->setText(QStringLiteral("Прогноз не построен для %1.").arg(dateTimeText(target)));
        pointBoundsLabel_->clear();
        pointMethodLabel_->clear();
        pointStatusLabel_->setText(
            QStringLiteral("%1. %2")
                .arg(QString::fromStdString(ForecastEngine::statusLabel(result.status)))
                .arg(QString::fromUtf8(result.message.c_str())));
        styleBanner(pointStatusLabel_, result.status == "limited" ? "warning" : "critical");
        pointZoneTable_->setRowCount(0);
        return;
    }

    const QString zoneLabel = zone.empty() ? QStringLiteral("вся парковка")
                                           : QString::fromStdString(zone);
    const double capacity = capacityFor(window_->settings(), zone);
    pointValueLabel_->setText(
        QStringLiteral("%1 авто • %2").arg(formatCount(result.value),
                                           formatPercent(result.occupancyPercent)));
    pointMetaLabel_->setText(
        QStringLiteral("На %1 • зона: %2 • горизонт: %3 ч • ёмкость: %4 авто\n"
                       "История: %5 бинов, полных дней: %6, покрытие: %7")
            .arg(dateTimeText(target))
            .arg(zoneLabel)
            .arg(formatCount(result.horizonHours, 1))
            .arg(formatInteger(capacity))
            .arg(result.historyBins)
            .arg(result.completeDays)
            .arg(formatPercent(result.coveragePercent)));
    pointBoundsLabel_->setText(
        QStringLiteral("Границы неопределённости: от %1 до %2 авто (ширина ±%3)")
            .arg(formatCount(result.lower))
            .arg(formatCount(result.upper))
            .arg(formatCount((result.upper - result.lower) / 2.0)));
    pointMethodLabel_->setText(
        QStringLiteral("Метод: %1 • Надёжность: %2 • Статус: %3")
            .arg(QString::fromStdString(ForecastEngine::methodLabel(result.method)))
            .arg(QString::fromStdString(ForecastEngine::reliabilityLabel(result.reliability)))
            .arg(QString::fromStdString(ForecastEngine::statusLabel(result.status))));
    pointStatusLabel_->setText(
        result.status == "ok"
            ? QStringLiteral("Прогноз построен. Метод выбран по минимальному MAE на backtest.")
            : QStringLiteral("Прогноз построен с ограничениями: смотрите предупреждения ниже."));
    styleBanner(pointStatusLabel_, result.status == "ok" ? "ok" : "warning");
    fillZoneForecast(pointZoneTable_, result);
    saveForecast(result);
}

void ForecastTab::runWeek() {
    const auto observations = window_->activeObservations();
    const std::string zone = selectedZone(weekZoneCombo_);
    const std::time_t startDate =
        static_cast<std::time_t>(weekDateEdit_->date().startOfDay().toSecsSinceEpoch());
    if (window_->database() == nullptr || observations.empty()) {
        weekSummaryLabel_->setText("—");
        weekMetaLabel_->setText(QStringLiteral("Нет данных в истории активной версии."));
        weekBestLabel_->setText(QStringLiteral("Обработайте фотографии или импортируйте историю."));
        styleBanner(weekBestLabel_, "warning");
        return;
    }

    ForecastEngine engine(window_->settings());
    lastWeek_ = engine.forecastWeek(observations, zone, startDate);
    const auto& result = lastWeek_;
    fillWarnings(weekWarningsLayout_, weekWarningsContainer_, result.warnings,
                 QString::fromUtf8(window_->settings().quality.detectorNote.c_str()));

    if (!result.ok) {
        weekSummaryLabel_->setText("—");
        weekMetaLabel_->setText(QStringLiteral("Недельный прогноз с %1 не построен.")
                                    .arg(dateText(startDate)));
        weekBestLabel_->setText(
            QStringLiteral("%1. %2")
                .arg(QString::fromStdString(ForecastEngine::statusLabel(result.status)))
                .arg(QString::fromUtf8(result.message.c_str())));
        styleBanner(weekBestLabel_, "warning");
        weekChart_->clear();
        weekTable_->setRowCount(0);
        weekZoneTable_->setRowCount(0);
        weekScoresTable_->setRowCount(0);
        updatingDayCombo_ = true;
        weekDayCombo_->clear();
        updatingDayCombo_ = false;
        weekHourChart_->clear();
        weekHourTable_->setRowCount(0);
        weekHourTable_->setColumnCount(0);
        return;
    }

    const QString zoneLabel = zone.empty() ? QStringLiteral("вся парковка")
                                           : QString::fromStdString(zone);
    weekSummaryLabel_->setText(
        QStringLiteral("Средняя заполняемость за неделю: %1")
            .arg(formatPercent(result.occupancyPercent)));
    weekMetaLabel_->setText(
        QStringLiteral("Период: %1 — %2 • зона: %3 • среднее: %4 авто/день • "
                       "метод: %5 • надёжность: %6 • история: %7 бинов • покрытие: %8")
            .arg(dateText(result.target))
            .arg(dateText(addDays(result.target, 6)))
            .arg(zoneLabel)
            .arg(formatCount(result.value))
            .arg(QString::fromStdString(ForecastEngine::methodLabel(result.method)))
            .arg(QString::fromStdString(ForecastEngine::reliabilityLabel(result.reliability)))
            .arg(result.historyBins)
            .arg(formatPercent(result.coveragePercent)));

    const DailyForecast* busiest = nullptr;
    const DailyForecast* calmest = nullptr;
    for (const auto& day : result.daily) {
        if (busiest == nullptr || day.value > busiest->value) {
            busiest = &day;
        }
        if (calmest == nullptr || day.value < calmest->value) {
            calmest = &day;
        }
    }
    if (busiest != nullptr && calmest != nullptr) {
        weekBestLabel_->setText(
            QStringLiteral("Самый загруженный день: %1, %2 — %3 авто (%4). "
                           "Самый свободный день: %5, %6 — %7 авто (%8). "
                           "Статус: %9.")
                .arg(weekdayTitle(dayOfWeek(busiest->dayStart)), dateText(busiest->dayStart))
                .arg(formatCount(busiest->value))
                .arg(formatPercent(busiest->occupancyPercent))
                .arg(weekdayTitle(dayOfWeek(calmest->dayStart)), dateText(calmest->dayStart))
                .arg(formatCount(calmest->value))
                .arg(formatPercent(calmest->occupancyPercent))
                .arg(QString::fromStdString(ForecastEngine::statusLabel(result.status))));
        styleBanner(weekBestLabel_, result.status == "ok" ? "ok" : "warning");
    }

    // Chart with uncertainty band.
    QVector<QDateTime> times;
    QVector<double> values;
    QVector<double> lower;
    QVector<double> upper;
    for (const auto& day : result.daily) {
        times.push_back(QDateTime::fromSecsSinceEpoch(day.dayStart));
        values.push_back(day.value);
        lower.push_back(day.lower);
        upper.push_back(day.upper);
    }
    weekChart_->setTimeSeries(times, values, lower, upper);

    // Daily table.
    weekTable_->clearContents();
    weekTable_->setRowCount(static_cast<int>(result.daily.size()));
    for (int row = 0; row < static_cast<int>(result.daily.size()); ++row) {
        const auto& day = result.daily[static_cast<std::size_t>(row)];
        QStringList zoneParts;
        for (const auto& [name, value] : day.zoneMean) {
            zoneParts << QStringLiteral("%1: %2").arg(QString::fromStdString(name), formatCount(value));
        }
        setCell(weekTable_, row, 0, dateText(day.dayStart), true);
        setCell(weekTable_, row, 1,
                weekdayTitle(dayOfWeek(day.dayStart)) +
                    (day.weekdayKnown ? QString() : QStringLiteral(" (не изучен)")));
        setCell(weekTable_, row, 2, formatCount(day.value), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekTable_, row, 3, formatCount(day.maxValue), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekTable_, row, 4, formatPercent(day.occupancyPercent), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekTable_, row, 5,
                QStringLiteral("%1 — %2").arg(formatCount(day.lower), formatCount(day.upper)),
                false, Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekTable_, row, 6,
                QString::fromStdString(ForecastEngine::reliabilityLabel(day.reliability)));
        setCell(weekTable_, row, 7, zoneParts.join(QStringLiteral("; ")));
    }

    // Zone averages for the week.
    std::map<std::string, double> zoneTotals;
    std::set<std::string> zoneNames;
    for (const auto& day : result.daily) {
        for (const auto& [name, value] : day.zoneMean) {
            zoneTotals[name] += value;
            zoneNames.insert(name);
        }
    }
    weekZoneTable_->clearContents();
    weekZoneTable_->setRowCount(static_cast<int>(zoneNames.size()));
    int zoneRow = 0;
    for (const auto& name : zoneNames) {
        const double mean = zoneTotals[name] / static_cast<double>(std::max<std::size_t>(1, result.daily.size()));
        const auto capIt = window_->settings().capacity.zones.find(name);
        const double cap = capIt != window_->settings().capacity.zones.end() ? capIt->second : 0.0;
        setCell(weekZoneTable_, zoneRow, 0, QString::fromStdString(name), true);
        setCell(weekZoneTable_, zoneRow, 1, formatCount(mean), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekZoneTable_, zoneRow, 2, cap > 0.0 ? formatInteger(cap) : "—", false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekZoneTable_, zoneRow, 3,
                cap > 0.0 ? formatPercent(Analytics::occupancyPercent(mean, cap)) : "—", false,
                Qt::AlignRight | Qt::AlignVCenter);
        ++zoneRow;
    }

    fillScores(weekScoresTable_, result.scores);

    updatingDayCombo_ = true;
    weekDayCombo_->clear();
    for (const auto& day : result.daily) {
        weekDayCombo_->addItem(QStringLiteral("%1, %2")
                                   .arg(weekdayTitle(dayOfWeek(day.dayStart)), dateText(day.dayStart)));
    }
    weekDayCombo_->setCurrentIndex(0);
    updatingDayCombo_ = false;
    fillWeekDetail(0);
    saveForecast(result);
}

void ForecastTab::fillWeekDetail(int index) {
    if (!lastWeek_.ok || index < 0 || index >= static_cast<int>(lastWeek_.daily.size())) {
        weekHourChart_->clear();
        weekHourTable_->setRowCount(0);
        weekHourTable_->setColumnCount(0);
        return;
    }
    const auto& day = lastWeek_.daily[static_cast<std::size_t>(index)];
    const std::time_t dayEnd = addDays(day.dayStart, 1);
    std::vector<ForecastPoint> points;
    for (const auto& point : lastWeek_.hourly) {
        if (point.time >= day.dayStart && point.time < dayEnd) {
            points.push_back(point);
        }
    }
    if (points.empty()) {
        weekHourChart_->clear();
        weekHourChart_->setPlaceholder(QStringLiteral("Нет почасовых данных для выбранного дня"));
        weekHourTable_->setRowCount(0);
        weekHourTable_->setColumnCount(0);
        return;
    }

    std::vector<std::string> zoneNames;
    for (const auto& [name, value] : points.front().zones) {
        (void)value;
        zoneNames.push_back(name);
    }

    QStringList labels;
    QVector<double> values;
    for (const auto& point : points) {
        const int hour = hourOfDay(point.time);
        labels << QStringLiteral("%1").arg(hour, 2, 10, QLatin1Char('0'));
        values.push_back(point.value);
    }
    weekHourChart_->setTitle(QStringLiteral("По часам: %1, %2")
                                 .arg(weekdayTitle(dayOfWeek(day.dayStart)), dateText(day.dayStart)));
    weekHourChart_->setBars(labels, values);

    QStringList headers = {QStringLiteral("Час"), QStringLiteral("Авто"),
                           QStringLiteral("Заполняемость")};
    for (const auto& name : zoneNames) {
        headers << QString::fromStdString(name);
    }
    weekHourTable_->clear();
    weekHourTable_->setColumnCount(headers.size());
    weekHourTable_->setHorizontalHeaderLabels(headers);
    weekHourTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    weekHourTable_->setRowCount(static_cast<int>(points.size()));
    for (int row = 0; row < static_cast<int>(points.size()); ++row) {
        const auto& point = points[static_cast<std::size_t>(row)];
        const int hour = hourOfDay(point.time);
        setCell(weekHourTable_, row, 0,
                QStringLiteral("%1:00–%2:00")
                    .arg(hour, 2, 10, QLatin1Char('0'))
                    .arg(hour + 1, 2, 10, QLatin1Char('0')));
        setCell(weekHourTable_, row, 1, formatCount(point.value), false,
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(weekHourTable_, row, 2, formatPercent(point.occupancyPercent), false,
                Qt::AlignRight | Qt::AlignVCenter);
        for (int column = 0; column < static_cast<int>(zoneNames.size()); ++column) {
            const auto found = point.zones.find(zoneNames[static_cast<std::size_t>(column)]);
            const double value = found == point.zones.end() ? 0.0 : found->second;
            setCell(weekHourTable_, row, 3 + column, formatCount(value), false,
                    Qt::AlignRight | Qt::AlignVCenter);
        }
    }
}

void ForecastTab::saveForecast(const ForecastResult& result) {
    Database* db = window_->database();
    if (db == nullptr || !result.ok) {
        return;
    }
    try {
        StoredForecast stored;
        stored.createdAt = formatIso(now());
        stored.mode = result.mode;
        stored.targetZone = result.targetZone;
        stored.originAt = formatIso(result.origin);
        stored.targetAt = formatIso(result.target);
        stored.horizonHours = result.horizonHours;
        stored.method = result.method;
        stored.value = result.value;
        stored.lowerBound = result.lower;
        stored.upperBound = result.upper;
        stored.occupancyPercent = result.occupancyPercent;
        stored.reliability = result.reliability;
        stored.status = result.status;
        stored.detailsJson =
            "{\"horizon_bins\":" + std::to_string(result.horizonBins) +
            ",\"history_bins\":" + std::to_string(result.historyBins) +
            ",\"complete_days\":" + std::to_string(result.completeDays) +
            ",\"coverage_percent\":" + std::to_string(result.coveragePercent) +
            ",\"warnings\":" + std::to_string(result.warnings.size()) + "}";
        db->saveForecast(stored);
    } catch (const std::exception&) {
        // Forecast history is auxiliary; UI remains usable if logging fails.
    }
}

}  // namespace parking::ui
