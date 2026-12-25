#include "parking/ui/MainWindow.hpp"
#include "parking/ui/Tabs.hpp"
#include "parking/ui/Widgets.hpp"

#include "parking/TimeUtils.hpp"

#include <QCalendarWidget>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDate>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTimeEdit>
#include <QTextCharFormat>
#include <QVBoxLayout>

#include <regex>
#include <set>

namespace parking::ui {
namespace {

QDate qdate(std::time_t value) {
    const std::tm tm = localTime(value);
    return QDate(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

std::time_t epoch(const QDate& date) {
    return makeLocalTime(date.year(), date.month(), date.day(), 0, 0, 0);
}

QString clockText(int minute) {
    return QStringLiteral("%1:%2").arg(minute / 60, 2, 10, QLatin1Char('0'))
        .arg(minute % 60, 2, 10, QLatin1Char('0'));
}

QString versionLabel(const DetectorVersion& version, bool dayHasData = false) {
    QString label = QStringLiteral("#%1  %2").arg(version.id)
        .arg(QString::fromStdString(version.name));
    if (!version.path.empty()) {
        label += QStringLiteral("  [%1]").arg(QString::fromStdString(version.path));
    }
    const std::regex confidencePattern("\\\"confidence\\\"\\s*:\\s*([-+0-9.eE]+)");
    const std::regex modePattern("\\\"mode\\\"\\s*:\\s*\\\"([^\\\"]+)\\\"");
    std::smatch match;
    if (std::regex_search(version.paramsJson, match, confidencePattern)) {
        label += QStringLiteral("  conf=%1").arg(QString::fromStdString(match[1].str()));
    }
    if (std::regex_search(version.paramsJson, match, modePattern)) {
        label += QStringLiteral("  %1").arg(QString::fromStdString(match[1].str()));
    }
    if (dayHasData) label += QStringLiteral("  • есть данные за день");
    return label;
}

}  // namespace

DataCoverageTab::DataCoverageTab(MainWindow* window) : QWidget(window), window_(window) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* card = makeCard(this, "panel");
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 14, 16, 16);
    layout->setSpacing(9);
    layout->addWidget(makeSectionTitle(QStringLiteral("Покрытие данных"), card));

    auto* versionRow = new QHBoxLayout();
    versionRow->addWidget(new QLabel(QStringLiteral("Используемая версия:"), card));
    versionCombo_ = new QComboBox(card);
    versionCombo_->setMinimumWidth(520);
    versionCombo_->setAccessibleName("coverage.version");
    versionRow->addWidget(versionCombo_, 1);
    versionRow->addWidget(new QLabel(QStringLiteral("Выбор здесь меняет активную версию для истории, статистики и прогнозов."), card));
    layout->addLayout(versionRow);

    summaryLabel_ = makeMutedLabel(QString(), card);
    layout->addWidget(summaryLabel_);
    layout->addWidget(makeMutedLabel(QStringLiteral(
        "Статус дня: красный — менее 50% интервалов, жёлтый — 50–89%, светло-зелёный — 90–99%, зелёный — полный день. Подчёркнутый день содержит внутренний разрыв не менее часа."), card));

    auto* mainRow = new QHBoxLayout();
    calendar_ = new QCalendarWidget(card);
    calendar_->setGridVisible(true);
    calendar_->setFirstDayOfWeek(Qt::Monday);
    calendar_->setMinimumWidth(360);
    mainRow->addWidget(calendar_, 0);

    auto* detail = new QVBoxLayout();
    detailLabel_ = makeBanner(QStringLiteral("Выберите день в календаре."), "info", card);
    detailLabel_->setWordWrap(true);
    detail->addWidget(detailLabel_);
    auto* dayVersionRow = new QHBoxLayout();
    dayVersionRow->addWidget(new QLabel(QStringLiteral("Версия с данными за выбранный день:"), card));
    dayVersionCombo_ = new QComboBox(card);
    dayVersionCombo_->setMinimumWidth(300);
    applyDayVersionButton_ = new QPushButton(QStringLiteral("Использовать"), card);
    applyDayVersionButton_->setObjectName("secondaryButton");
    dayVersionRow->addWidget(dayVersionCombo_, 1);
    dayVersionRow->addWidget(applyDayVersionButton_);
    detail->addLayout(dayVersionRow);
    detail->addWidget(new QLabel(QStringLiteral(
        "Шкала: 144 интервала по 10 минут. Серый — наблюдений нет; зелёный — запись есть, даже если автомобилей 0."), card));
    timeline_ = new QTableWidget(24, 6, card);
    timeline_->setObjectName("coverage.timeline");
    timeline_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    timeline_->setSelectionMode(QAbstractItemView::NoSelection);
    timeline_->horizontalHeader()->hide();
    timeline_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    timeline_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    timeline_->setMinimumHeight(300);
    detail->addWidget(timeline_, 1);
    mainRow->addLayout(detail, 1);
    layout->addLayout(mainRow, 1);

    auto* sourceRow = new QHBoxLayout();
    folderEdit_ = new QLineEdit(card);
    folderEdit_->setPlaceholderText(QStringLiteral("Папка с фотографиями для добавления или пересчёта"));
    folderEdit_->setAccessibleName("coverage.folder");
    auto* browse = new QPushButton(QStringLiteral("Папка…"), card);
    browse->setObjectName("secondaryButton");
    sourceRow->addWidget(new QLabel(QStringLiteral("Источник:"), card));
    sourceRow->addWidget(folderEdit_, 1);
    sourceRow->addWidget(browse);
    layout->addLayout(sourceRow);

    auto* operationRow = new QHBoxLayout();
    operationRow->addWidget(new QLabel(QStringLiteral("Диапазон:"), card));
    fromTime_ = new QTimeEdit(QTime(0, 0), card);
    toTime_ = new QTimeEdit(QTime(23, 59), card);
    fromTime_->setDisplayFormat("HH:mm");
    toTime_->setDisplayFormat("HH:mm");
    operationRow->addWidget(fromTime_);
    operationRow->addWidget(new QLabel(QStringLiteral("—"), card));
    operationRow->addWidget(toTime_);
    replaceCheck_ = new QCheckBox(QStringLiteral("Заменить существующие результаты выбранной версии"), card);
    replaceCheck_->setToolTip(QStringLiteral("Без флажка добавляются только новые SHA-256. С флажком диапазон заменяется транзакционно после успешной обработки."));
    operationRow->addWidget(replaceCheck_);
    processButton_ = new QPushButton(QStringLiteral("Обработать выбранный диапазон"), card);
    processButton_->setObjectName("primaryButton");
    operationRow->addWidget(processButton_);
    layout->addLayout(operationRow);
    root->addWidget(card);

    QObject::connect(versionCombo_, &QComboBox::currentIndexChanged, this,
                     [this](int) { selectActiveVersion(); });
    QObject::connect(calendar_, &QCalendarWidget::selectionChanged, this,
                     [this]() { refreshSelectedDay(); });
    QObject::connect(calendar_, &QCalendarWidget::currentPageChanged, this,
                     [this](int, int) { refresh(); });
    QObject::connect(browse, &QPushButton::clicked, this, [this]() { browseFolder(); });
    QObject::connect(applyDayVersionButton_, &QPushButton::clicked, this,
                     [this]() { applyDayVersion(); });
    QObject::connect(processButton_, &QPushButton::clicked, this,
                     [this]() { processSelectedRange(); });
    refresh();
}

void DataCoverageTab::refreshVersionSelectors() {
    Database* db = window_->database();
    if (db == nullptr) return;
    const int active = window_->activeVersionId();
    const bool oldBlock = versionCombo_->blockSignals(true);
    versionCombo_->clear();
    for (const auto& version : db->detectorVersions()) {
        versionCombo_->addItem(versionLabel(version), version.id);
    }
    const int activeIndex = versionCombo_->findData(active);
    if (activeIndex >= 0) versionCombo_->setCurrentIndex(activeIndex);
    versionCombo_->blockSignals(oldBlock);
}

void DataCoverageTab::selectActiveVersion() {
    const int id = versionCombo_->currentData().toInt();
    if (id > 0 && id != window_->activeVersionId()) window_->setActiveVersion(id);
}

void DataCoverageTab::applyDayVersion() {
    const int id = dayVersionCombo_->currentData().toInt();
    if (id > 0 && id != window_->activeVersionId()) window_->setActiveVersion(id);
}

void DataCoverageTab::refresh() {
    Database* db = window_->database();
    if (db == nullptr) {
        summaryLabel_->setText(QStringLiteral("База данных недоступна."));
        detailLabel_->setText(QStringLiteral("Подключите SQLite, чтобы увидеть покрытие."));
        return;
    }
    try {
        refreshVersionSelectors();
        const int versionId = window_->activeVersionId();
        if (versionId <= 0) {
            summaryLabel_->setText(QStringLiteral("Нет активной версии детектора. Сначала обработайте фотографии."));
            return;
        }
        const auto all = db->observationsForVersion(versionId);
        const QDate first = QDate(calendar_->yearShown(), calendar_->monthShown(), 1);
        const auto days = db->observationDays(versionId, epoch(first), epoch(first.addMonths(1)));
        calendar_->setDateTextFormat(QDate(), QTextCharFormat());
        for (const auto day : days) {
            const auto data = db->coverageDay(day, versionId);
            const double coverage = 100.0 * data.observedBins / 144.0;
            QTextCharFormat format;
            if (coverage >= 100.0) {
                format.setBackground(QColor(139, 207, 157));
                format.setForeground(QColor(18, 74, 37));
            } else if (coverage >= 90.0) {
                format.setBackground(QColor(205, 237, 216));
                format.setForeground(QColor(24, 94, 50));
            } else if (coverage >= 50.0) {
                format.setBackground(QColor(255, 239, 190));
                format.setForeground(QColor(114, 77, 0));
            } else {
                format.setBackground(QColor(255, 220, 210));
                format.setForeground(QColor(132, 52, 36));
            }
            bool suspicious = false;
            for (int slot = 1; slot < 143 && !suspicious;) {
                if (data.observationsPerBin[static_cast<std::size_t>(slot)] > 0) { ++slot; continue; }
                const int begin = slot;
                while (slot < 143 && data.observationsPerBin[static_cast<std::size_t>(slot)] == 0) ++slot;
                suspicious = slot - begin >= 6 && slot < 143;
            }
            if (suspicious) {
                format.setFontWeight(QFont::DemiBold);
                format.setFontUnderline(true);
            }
            calendar_->setDateTextFormat(qdate(day), format);
        }
        std::set<std::time_t> bins;
        for (const auto& row : all) {
            if (row.qualityFlags.find("capture_time_from_") == std::string::npos) bins.insert(floorToBin(row.capturedEpoch, 10));
        }
        double periodCoverage = 0.0;
        if (!all.empty()) {
            const auto start = dayStart(all.front().capturedEpoch);
            const auto end = addDays(dayStart(all.back().capturedEpoch), 1);
            const int expected = static_cast<int>((end - start) / 600);
            if (expected > 0) periodCoverage = 100.0 * bins.size() / expected;
        }
        summaryLabel_->setText(QStringLiteral("Активная версия: %1 • наблюдений: %2 • дней: %3 • покрытие периода: %4%")
            .arg(QString::fromStdString(window_->activeVersionName())).arg(all.size()).arg(days.size())
                 .arg(periodCoverage, 0, 'f', 1));
        refreshSelectedDay();
    } catch (const std::exception& error) {
        summaryLabel_->setText(QStringLiteral("Ошибка чтения покрытия: %1").arg(QString::fromUtf8(error.what())));
    }
}

void DataCoverageTab::refreshSelectedDay() {
    Database* db = window_->database();
    if (db == nullptr || window_->activeVersionId() <= 0) return;
    const auto day = epoch(calendar_->selectedDate());
    const auto data = db->coverageDay(day, window_->activeVersionId());
    const double percent = 100.0 * data.observedBins / 144.0;
    int workBins = 0;
    for (int slot = 42; slot < 114; ++slot) if (data.observationsPerBin[static_cast<std::size_t>(slot)] > 0) ++workBins;
    const QString firstLast = data.firstMinute < 0 ? QStringLiteral("нет данных")
        : clockText(data.firstMinute) + QStringLiteral(" — ") + clockText(data.lastMinute);
    QString gaps;
    for (const auto& gap : data.missingRanges) {
        if (!gaps.isEmpty()) gaps += QStringLiteral(", ");
        gaps += QString::fromStdString(gap);
    }
    if (gaps.isEmpty()) gaps = QStringLiteral("нет");
    detailLabel_->setText(QStringLiteral("%1 • %2 наблюдений • %3/144 интервалов (%4%) • рабочие часы 07:00–19:00: %5/72\nПервое/последнее достоверное: %6 • пропуски: %7 • нулевых наблюдений: %8 • недостоверное время: %9")
        .arg(calendar_->selectedDate().toString("dd.MM.yyyy")).arg(data.observations).arg(data.observedBins)
        .arg(percent, 0, 'f', 1).arg(workBins).arg(firstLast).arg(gaps)
        .arg(data.zeroVehicleObservations).arg(data.untrustedTimestampObservations));

    const bool blocked = dayVersionCombo_->blockSignals(true);
    dayVersionCombo_->clear();
    const auto ids = db->detectorVersionsForDay(day);
    for (const int id : ids) {
        const auto version = db->detectorVersion(id);
        if (version) dayVersionCombo_->addItem(versionLabel(*version, true), id);
    }
    const int dayIndex = dayVersionCombo_->findData(window_->activeVersionId());
    if (dayIndex >= 0) dayVersionCombo_->setCurrentIndex(dayIndex);
    dayVersionCombo_->blockSignals(blocked);
    applyDayVersionButton_->setEnabled(dayVersionCombo_->count() > 0);

    for (int slot = 0; slot < 144; ++slot) {
        const int row = slot / 6, col = slot % 6;
        const int count = data.observationsPerBin[static_cast<std::size_t>(slot)];
        const int minute = slot * 10;
        auto* item = new QTableWidgetItem(count > 0 ? QStringLiteral("●") : QStringLiteral("—"));
        item->setTextAlignment(Qt::AlignCenter);
        const QString time = clockText(minute) + QStringLiteral("–") + clockText(minute + 10);
        item->setToolTip(count > 0
            ? QStringLiteral("%1 • записей: %2 • автомобилей всего: %3").arg(time).arg(count)
                  .arg(data.vehiclesPerBin[static_cast<std::size_t>(slot)])
            : QStringLiteral("%1 • наблюдений нет; это не означает нулевую заполняемость").arg(time));
        item->setBackground(count > 0 ? QColor(205, 237, 216) : QColor(238, 240, 243));
        item->setForeground(count > 0 ? QColor(24, 113, 57) : QColor(115, 122, 130));
        timeline_->setItem(row, col, item);
    }
    for (int hour = 0; hour < 24; ++hour)
        timeline_->setVerticalHeaderItem(hour, new QTableWidgetItem(QStringLiteral("%1:00").arg(hour, 2, 10, QLatin1Char('0'))));
    bool modelReady = false;
    if (const auto version = db->detectorVersion(window_->activeVersionId())) {
        std::filesystem::path model = std::filesystem::u8path(version->path);
        if (model.is_relative()) model = window_->settings().rootDir / model;
        const QString modelPath = QDir::toNativeSeparators(QString::fromStdString(model.u8string()));
        modelReady = modelPath.endsWith(QStringLiteral(".onnx"), Qt::CaseInsensitive) && QFileInfo(modelPath).isFile();
        if (!modelReady) {
            detailLabel_->setToolTip(QStringLiteral("Для обработки нужен существующий файл .onnx. Эта версия может быть импортом CSV и подходит только для просмотра истории."));
        } else {
            detailLabel_->setToolTip(QString());
        }
    }
    processButton_->setEnabled(QFileInfo(folderEdit_->text()).isDir() && dayVersionCombo_->count() > 0 && modelReady);
}

void DataCoverageTab::browseFolder() {
    const QString folder = QFileDialog::getExistingDirectory(this, QStringLiteral("Папка с фотографиями"));
    if (!folder.isEmpty()) folderEdit_->setText(folder);
    refreshSelectedDay();
}

void DataCoverageTab::processSelectedRange() {
    const QString path = folderEdit_->text().trimmed();
    if (!QFileInfo(path).isDir()) {
        QMessageBox::warning(this, QStringLiteral("Папка не найдена"), QStringLiteral("Выберите папку с фотографиями."));
        return;
    }
    const QDate date = calendar_->selectedDate();
    const QTime begin = fromTime_->time(), finish = toTime_->time();
    if (begin == finish) {
        QMessageBox::warning(this, QStringLiteral("Некорректный диапазон"), QStringLiteral("Начало и конец диапазона совпадают."));
        return;
    }
    const auto from = makeLocalTime(date.year(), date.month(), date.day(), begin.hour(), begin.minute(), 0);
    QDate endDate = date;
    if (finish <= begin || finish == QTime(23, 59)) endDate = endDate.addDays(1);
    const auto to = makeLocalTime(endDate.year(), endDate.month(), endDate.day(), finish.hour(), finish.minute(), 0);
    const bool replace = replaceCheck_->isChecked();
    if (replace) {
        const auto answer = QMessageBox::warning(this, QStringLiteral("Подтвердите замену"),
            QStringLiteral("Будут заменены только данные выбранной версии в диапазоне %1–%2. Другие версии сохранятся. При ошибке старые данные останутся. Продолжить?")
                .arg(QString::fromUtf8(formatDateTimeRu(from).c_str()))
                .arg(QString::fromUtf8(formatDateTimeRu(to - 1).c_str())),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) return;
    }
    window_->processRange(std::filesystem::u8path(path.toUtf8().constData()), from, to, replace,
                          window_->activeVersionId());
}

}  // namespace parking::ui
