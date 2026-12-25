#include "parking/ui/MainWindow.hpp"
#include "parking/ui/Tabs.hpp"
#include "parking/ui/Widgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "parking/Analytics.hpp"
#include "parking/Batch.hpp"
#include "parking/Config.hpp"
#include "parking/HistoryImport.hpp"
#include "parking/ImageLoader.hpp"
#include "parking/Sha256.hpp"
#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <sstream>
#include <regex>
#include <unordered_set>
#include <utility>

namespace parking::ui {
namespace {

std::string jsonEscape(const std::string& value) {
    std::string result;
    result.reserve(value.size() + 8);
    for (const char c : value) {
        switch (c) {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default: result += c; break;
        }
    }
    return result;
}

void setCell(QTableWidget* table, int row, int column, const QString& text,
             Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignVCenter) {
    auto* item = new QTableWidgetItem(text);
    item->setTextAlignment(alignment);
    table->setItem(row, column, item);
}

QString flagsToText(const std::string& flags) {
    QStringList parts;
    for (const auto& flag : Analytics::splitFlags(flags)) {
        parts << QString::fromStdString(Analytics::flagLabel(flag));
    }
    return parts.isEmpty() ? QStringLiteral("—") : parts.join(QStringLiteral(", "));
}

std::optional<double> jsonNumber(const std::string& json, const std::string& key) {
    const std::regex pattern("\\\"" + key + "\\\"\\s*:\\s*([-+0-9.eE]+)");
    std::smatch match;
    if (!std::regex_search(json, match, pattern)) return std::nullopt;
    try { return std::stod(match[1].str()); } catch (...) { return std::nullopt; }
}

std::optional<std::string> jsonStringValue(const std::string& json, const std::string& key) {
    const std::regex pattern("\\\"" + key + "\\\"\\s*:\\s*\\\"([^\\\"]*)\\\"");
    std::smatch match;
    if (!std::regex_search(json, match, pattern)) return std::nullopt;
    return match[1].str();
}

}  // namespace

ProcessingTab::ProcessingTab(MainWindow* window) : QWidget(window), window_(window) {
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

    // Load detector defaults from the protected detector config (read-only).
    AppConfig detectorConfig;
    bool loadedConfig = false;
    try {
        detectorConfig = Config::load(window_->settings().detectorConfigPath);
        loadedConfig = true;
    } catch (const std::exception&) {
        detectorConfig = AppConfig{};
    }

    // Processing options panel.
    auto* optionsPanel = makeCard(content, "panel");
    auto* optionsLayout = new QVBoxLayout(optionsPanel);
    optionsLayout->setContentsMargins(16, 12, 16, 14);
    optionsLayout->setSpacing(10);
    optionsLayout->addWidget(makeSectionTitle(QStringLiteral("Обработка фотографий"), optionsPanel));

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(1, 1);

    grid->addWidget(new QLabel(QStringLiteral("Папка с фотографиями:"), optionsPanel), 0, 0);
    folderEdit_ = new QLineEdit(optionsPanel);
    folderEdit_->setText(loadedConfig && !detectorConfig.imagesDir.empty()
                             ? QDir::toNativeSeparators(
                                   QString::fromStdString(detectorConfig.imagesDir.u8string()))
                             : QStringLiteral("data\\input"));
    folderEdit_->setToolTip(QStringLiteral(
        "Поместите в data\\input отдельные .jpg-файлы или папки с фотографиями. "
        "Отдельные файлы дадут <имя>_<режим>_marked.jpg, папка <имя> — папку "
        "<имя>_<режим>_marked с фото <имя>_<режим>_marked.jpg (вложенная структура "
        "сохраняется)."));
    grid->addWidget(folderEdit_, 0, 1);
    auto* browseFolderButton = new QPushButton(QStringLiteral("Обзор…"), optionsPanel);
    browseFolderButton->setObjectName("secondaryButton");
    grid->addWidget(browseFolderButton, 0, 2);

    grid->addWidget(new QLabel(QStringLiteral("Модель ONNX:"), optionsPanel), 1, 0);
    modelEdit_ = new QLineEdit(optionsPanel);
    modelEdit_->setText(loadedConfig && !detectorConfig.detector.modelPath.empty()
                            ? QDir::toNativeSeparators(
                                  QString::fromStdString(detectorConfig.detector.modelPath.u8string()))
                            : QStringLiteral("models\\best.onnx"));
    grid->addWidget(modelEdit_, 1, 1);
    auto* browseModelButton = new QPushButton(QStringLiteral("Обзор…"), optionsPanel);
    browseModelButton->setObjectName("secondaryButton");
    grid->addWidget(browseModelButton, 1, 2);

    auto* paramsRow = new QHBoxLayout();
    paramsRow->setSpacing(10);
    paramsRow->addWidget(new QLabel(QStringLiteral("Confidence:"), optionsPanel));
    confidenceSpin_ = new QDoubleSpinBox(optionsPanel);
    confidenceSpin_->setRange(0.05, 0.95);
    confidenceSpin_->setSingleStep(0.05);
    confidenceSpin_->setDecimals(2);
    confidenceSpin_->setValue(loadedConfig ? detectorConfig.detector.confidence : 0.25);
    paramsRow->addWidget(confidenceSpin_);
    paramsRow->addSpacing(12);
    paramsRow->addWidget(new QLabel(QStringLiteral("Режим детекции:"), optionsPanel));
    modeCombo_ = new QComboBox(optionsPanel);
    modeCombo_->addItems({QStringLiteral("whole"), QStringLiteral("tiling")});
    if (loadedConfig) {
        const int modeIndex = modeCombo_->findText(
            QString::fromStdString(detectorConfig.detector.mode));
        if (modeIndex >= 0) {
            modeCombo_->setCurrentIndex(modeIndex);
        }
    }
    paramsRow->addWidget(modeCombo_);
    paramsRow->addSpacing(12);
    previewCheck_ = new QCheckBox(QStringLiteral("Сохранять фото с разметкой"), optionsPanel);
    previewCheck_->setChecked(loadedConfig ? detectorConfig.preview.enabled : true);
    previewCheck_->setToolTip(QStringLiteral(
        "Сохранять .jpg с отмеченными автомобилями в data\\output "
        "(каждый preview.every_n-й кадр; режим обработки входит в имя файла)."));
    paramsRow->addWidget(previewCheck_);
    paramsRow->addSpacing(12);
    forceCheck_ = new QCheckBox(QStringLiteral("Принудительно повторно обработать"), optionsPanel);
    forceCheck_->setChecked(false);
    forceCheck_->setToolTip(QStringLiteral(
        "Не пропускать фотографии, уже сохранённые в истории для этой модели, режима "
        "и параметров. Результаты текущего режима будут обновлены."));
    paramsRow->addWidget(forceCheck_);
    paramsRow->addStretch(1);
    grid->addLayout(paramsRow, 2, 0, 1, 3);

    optionsLayout->addLayout(grid);

    auto* actionsRow = new QHBoxLayout();
    actionsRow->setSpacing(8);
    startButton_ = new QPushButton(QStringLiteral("Запустить обработку"), optionsPanel);
    cancelButton_ = new QPushButton(QStringLiteral("Отмена"), optionsPanel);
    cancelButton_->setObjectName("dangerButton");
    cancelButton_->setEnabled(false);
    auto* importButton = new QPushButton(QStringLiteral("Импортировать occupancy.csv…"), optionsPanel);
    importButton->setObjectName("secondaryButton");
    actionsRow->addWidget(startButton_);
    actionsRow->addWidget(cancelButton_);
    actionsRow->addSpacing(12);
    actionsRow->addWidget(importButton);
    actionsRow->addStretch(1);
    optionsLayout->addLayout(actionsRow);

    progressBar_ = new QProgressBar(optionsPanel);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setFormat(QStringLiteral("%v / %m"));
    optionsLayout->addWidget(progressBar_);
    progressLabel_ = makeMutedLabel(
        QStringLiteral("Поместите .jpg-файлы или папки с фото в data\\input и запустите обработку. "
                       "Отмеченные фото сохраняются в data\\output, история — в SQLite. "
                       "Уже обработанные фото с тем же содержимым и настройками пропускаются."),
        optionsPanel);
    optionsLayout->addWidget(progressLabel_);
    layout->addWidget(optionsPanel);

    // Results panel.
    auto* resultsPanel = makeCard(content, "panel");
    auto* resultsLayout = new QVBoxLayout(resultsPanel);
    resultsLayout->setContentsMargins(16, 12, 16, 14);
    resultsLayout->setSpacing(8);
    auto* resultsHeader = new QHBoxLayout();
    resultsHeader->addWidget(makeSectionTitle(QStringLiteral("Результаты обработки"), resultsPanel));
    resultsHeader->addStretch(1);
    previewButton_ = new QPushButton(QStringLiteral("Открыть папку результатов"), resultsPanel);
    previewButton_->setObjectName("secondaryButton");
    previewButton_->setEnabled(false);
    resultsHeader->addWidget(previewButton_);
    resultsLayout->addLayout(resultsHeader);
    summaryLabel_ = makeMutedLabel(QString(), resultsPanel);
    resultsLayout->addWidget(summaryLabel_);

    resultTable_ = new QTableWidget(resultsPanel);
    resultTable_->setColumnCount(6);
    resultTable_->setHorizontalHeaderLabels({QStringLiteral("Кадр"), QStringLiteral("Время съёмки"),
                                             QStringLiteral("Авто"), QStringLiteral("Зоны"),
                                             QStringLiteral("Средняя уверенность"),
                                             QStringLiteral("Флаги качества")});
    configureTable(resultTable_);
    resultTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    resultTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    resultTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    resultTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    resultTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    resultTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    resultTable_->setMinimumHeight(230);
    resultsLayout->addWidget(resultTable_);

    resultsLayout->addWidget(
        makeMutedLabel(QStringLiteral("Журнал обработки и ошибок"), resultsPanel));
    logEdit_ = new QPlainTextEdit(resultsPanel);
    logEdit_->setReadOnly(true);
    logEdit_->setMaximumHeight(110);
    resultsLayout->addWidget(logEdit_);
    layout->addWidget(resultsPanel);

    // Version comparison panel.
    auto* comparePanel = makeCard(content, "panel");
    auto* compareLayout = new QVBoxLayout(comparePanel);
    compareLayout->setContentsMargins(16, 12, 16, 14);
    compareLayout->setSpacing(8);
    compareLayout->addWidget(makeSectionTitle(QStringLiteral("Сравнение версий детектора"),
                                              comparePanel));
    auto* compareRow = new QHBoxLayout();
    compareRow->setSpacing(8);
    compareRow->addWidget(new QLabel(QStringLiteral("Версия A:"), comparePanel));
    compareACombo_ = new QComboBox(comparePanel);
    compareACombo_->setMinimumWidth(220);
    compareRow->addWidget(compareACombo_);
    compareRow->addSpacing(10);
    compareRow->addWidget(new QLabel(QStringLiteral("Версия B:"), comparePanel));
    compareBCombo_ = new QComboBox(comparePanel);
    compareBCombo_->setMinimumWidth(220);
    compareRow->addWidget(compareBCombo_);
    auto* compareButton = new QPushButton(QStringLiteral("Сравнить"), comparePanel);
    compareRow->addWidget(compareButton);
    compareRow->addStretch(1);
    compareLayout->addLayout(compareRow);
    compareLabel_ = makeBanner(QStringLiteral("Обработайте фотографии другой моделью или с другими "
                                              "параметрами, чтобы сравнить версии."),
                               "info", comparePanel);
    compareLayout->addWidget(compareLabel_);
    layout->addWidget(comparePanel);
    layout->addStretch(1);

    QObject::connect(browseFolderButton, &QPushButton::clicked, this, [this]() { browseFolder(); });
    QObject::connect(browseModelButton, &QPushButton::clicked, this, [this]() { browseModel(); });
    QObject::connect(startButton_, &QPushButton::clicked, this, [this]() { startProcessing(); });
    QObject::connect(cancelButton_, &QPushButton::clicked, this, [this]() { cancelProcessing(); });
    QObject::connect(importButton, &QPushButton::clicked, this, [this]() { importCsv(); });
    QObject::connect(previewButton_, &QPushButton::clicked, this, [this]() { openOutputFolder(); });
    QObject::connect(compareButton, &QPushButton::clicked, this, [this]() { compareVersions(); });

    pollTimer_ = new QTimer(this);
    pollTimer_->setInterval(120);
    QObject::connect(pollTimer_, &QTimer::timeout, this, [this]() { pollWorker(); });
    pollTimer_->start();

    folderEdit_->setAccessibleName("processing.folder");
    modelEdit_->setAccessibleName("processing.model");
    confidenceSpin_->setAccessibleName("processing.confidence");
    modeCombo_->setAccessibleName("processing.mode");
    previewCheck_->setAccessibleName("processing.preview");
    forceCheck_->setAccessibleName("processing.force");
    progressBar_->setAccessibleName("processing.progress");
    progressLabel_->setAccessibleName("processing.progressLabel");
    summaryLabel_->setAccessibleName("processing.summary");
    logEdit_->setAccessibleName("processing.log");
    resultTable_->setObjectName("processing.results");
    compareACombo_->setAccessibleName("processing.compareA");
    compareBCombo_->setAccessibleName("processing.compareB");
    compareButton->setAccessibleName("processing.compareButton");
    compareLabel_->setAccessibleName("processing.compareResult");
    startButton_->setAccessibleName("processing.start");
    cancelButton_->setAccessibleName("processing.cancel");
    importButton->setAccessibleName("processing.import");
    previewButton_->setAccessibleName("processing.openResults");
    browseFolderButton->setAccessibleName("processing.browseFolder");
    browseModelButton->setAccessibleName("processing.browseModel");
}

ProcessingTab::~ProcessingTab() {
    if (pollTimer_ != nullptr) {
        pollTimer_->stop();
    }
    cancel_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
}

void ProcessingTab::browseFolder() {
    const QString start = folderEdit_->text().isEmpty()
                              ? QString::fromStdString(window_->settings().rootDir.u8string())
                              : folderEdit_->text();
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Папка с фотографиями"),
                                                          start);
    if (!dir.isEmpty()) {
        folderEdit_->setText(QDir::toNativeSeparators(dir));
    }
}

void ProcessingTab::browseModel() {
    const QString start = modelEdit_->text().isEmpty()
                              ? QString::fromStdString(window_->settings().rootDir.u8string())
                              : modelEdit_->text();
    const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Модель ONNX"), start,
                                                      QStringLiteral("ONNX модели (*.onnx);;Все файлы (*)"));
    if (!file.isEmpty()) {
        modelEdit_->setText(QDir::toNativeSeparators(file));
    }
}

void ProcessingTab::appendLog(const QString& line) {
    logEdit_->appendPlainText(QDateTime::currentDateTime().toString("HH:mm:ss  ") + line);
}

void ProcessingTab::startProcessing() {
    if (worker_.joinable()) {
        return;
    }
    const QString folderText = QDir::fromNativeSeparators(folderEdit_->text().trimmed());
    const QString modelText = QDir::fromNativeSeparators(modelEdit_->text().trimmed());
    if (folderText.isEmpty() ||
        !QFileInfo(folderText).isDir()) {
        appendLog(QStringLiteral("Ошибка: папка с фотографиями не найдена: ") + folderText);
        progressLabel_->setText(QStringLiteral("Папка с фотографиями не найдена."));
        pendingRangeFrom_ = 0;
        pendingRangeTo_ = 0;
        pendingReplaceRange_ = false;
        pendingSelectedParamsJson_.clear();
        pendingDetectorVersionId_ = 0;
        return;
    }
    if (modelText.isEmpty() || !QFileInfo(modelText).isFile()) {
        appendLog(QStringLiteral("Ошибка: файл модели ONNX не найден: ") + modelText);
        progressLabel_->setText(QStringLiteral("Файл модели ONNX не найден."));
        pendingRangeFrom_ = 0;
        pendingRangeTo_ = 0;
        pendingReplaceRange_ = false;
        pendingSelectedParamsJson_.clear();
        pendingDetectorVersionId_ = 0;
        return;
    }

    AppConfig config;
    try {
        config = Config::load(window_->settings().detectorConfigPath);
    } catch (const std::exception& error) {
        appendLog(QStringLiteral("Ошибка чтения конфигурации детектора: ") +
                  QString::fromUtf8(error.what()));
        pendingRangeFrom_ = 0;
        pendingRangeTo_ = 0;
        pendingReplaceRange_ = false;
        pendingSelectedParamsJson_.clear();
        pendingDetectorVersionId_ = 0;
        return;
    }

    if (!pendingSelectedParamsJson_.empty()) {
        if (const auto value = jsonNumber(pendingSelectedParamsJson_, "iou")) config.detector.iou = *value;
        if (const auto value = jsonNumber(pendingSelectedParamsJson_, "imgsz")) config.detector.imgsz = static_cast<int>(*value);
        if (const auto value = jsonNumber(pendingSelectedParamsJson_, "rows")) config.detector.tiling.rows = static_cast<int>(*value);
        if (const auto value = jsonNumber(pendingSelectedParamsJson_, "cols")) config.detector.tiling.cols = static_cast<int>(*value);
        if (const auto value = jsonNumber(pendingSelectedParamsJson_, "overlap")) config.detector.tiling.overlap = *value;
        if (const auto value = jsonNumber(pendingSelectedParamsJson_, "merge_iou")) config.detector.tiling.mergeIou = *value;
    }

    const std::string runId = BatchProcessor::makeRunId();
    const std::filesystem::path root = window_->settings().rootDir;
    const std::filesystem::path sourceDir = std::filesystem::u8path(folderText.toUtf8().constData());
    const std::filesystem::path modelPath = std::filesystem::u8path(modelText.toUtf8().constData());
    const std::filesystem::path outputDir =
        (root / "data" / "runs" / std::filesystem::u8path(runId)).lexically_normal();
    std::filesystem::path markedOutputDir = config.outputDir;
    if (markedOutputDir.is_relative()) {
        markedOutputDir = (root / markedOutputDir).lexically_normal();
    }

    config.imagesDir = sourceDir;
    config.outputDir = outputDir;
    config.detector.modelPath = modelPath;
    config.detector.confidence = static_cast<float>(confidenceSpin_->value());
    config.detector.mode = modeCombo_->currentText().toStdString();
    if (config.detector.mode == "tiling" && config.detector.tiling.rows <= 1) {
        config.detector.tiling.rows = 4;
        config.detector.tiling.cols = 4;
    }

    pendingSourceDir_ = sourceDir;
    pendingOutputDir_ = outputDir;
    pendingMarkedOutputDir_ = markedOutputDir;
    pendingModelPath_ = modelPath;
    pendingConfidence_ = confidenceSpin_->value();
    pendingMode_ = modeCombo_->currentText();
    runStarted_ = QDateTime::currentDateTime();

    // Detector version fingerprint covers both the model file and the effective
    // detection parameters: the same ONNX with another confidence/mode or
    // tiling must become a separate history version for comparison.
    std::error_code digestError;
    pendingModelDigest_ = std::filesystem::exists(modelPath, digestError)
                              ? sha256File(modelPath)
                              : sha256Bytes(modelPath.u8string());
    {
        std::ostringstream params;
        params << "{\"confidence\":" << config.detector.confidence
               << ",\"iou\":" << config.detector.iou
               << ",\"imgsz\":" << config.detector.imgsz
               << ",\"mode\":\"" << jsonEscape(config.detector.mode)
               << "\",\"tiling\":{\"rows\":" << config.detector.tiling.rows
               << ",\"cols\":" << config.detector.tiling.cols
               << ",\"overlap\":" << config.detector.tiling.overlap
               << ",\"merge_iou\":" << config.detector.tiling.mergeIou
               << "},\"model\":\"" << jsonEscape(modelPath.u8string())
               << "\",\"model_sha256\":\"" << pendingModelDigest_ << "\"}";
        pendingParamsJson_ = params.str();
    }
    pendingVersionSha_ = detectorVersionSha(pendingModelDigest_, pendingParamsJson_);

    // Preload hashes already stored for this exact detector version (model +
    // parameters + processing mode). Matching photos are skipped before
    // decoding/inference; force reprocess ignores this set.
    std::vector<std::string> processedHashes;
    const bool rangeProcessing = pendingRangeFrom_ > 0 && pendingRangeTo_ > pendingRangeFrom_;
    const bool forceReprocess = forceCheck_->isChecked() || pendingReplaceRange_;
    Database* db = window_->database();
    if (!forceReprocess && db != nullptr) {
        try {
            if (const auto existing = db->detectorVersionBySha(pendingVersionSha_)) {
                processedHashes = db->processedImageHashes(existing->id);
            }
        } catch (const std::exception& error) {
            appendLog(QStringLiteral("Не удалось прочитать историю обработанных фото: ") +
                      QString::fromUtf8(error.what()));
        }
    }

    // Preflight by content hash. This is informational and does not replace
    // BatchProcessor's authoritative skip check before inference.
    try {
        const auto candidates = ImageLoader(sourceDir).list();
        std::vector<std::string> sameVersionList = processedHashes;
        if (db != nullptr) {
            const auto exact = db->detectorVersionBySha(pendingVersionSha_);
            if (exact) sameVersionList = db->processedImageHashes(exact->id);
        }
        std::unordered_set<std::string> sameVersion(sameVersionList.begin(), sameVersionList.end());
        std::unordered_set<std::string> anyVersion;
        if (db != nullptr) {
            const auto hashes = db->processedImageHashes(0);
            anyVersion.insert(hashes.begin(), hashes.end());
        }
        std::unordered_set<std::string> current;
        int scanned = 0, newCount = 0, currentVersion = 0, duplicateCount = 0, otherVersion = 0;
        int hashFailures = 0;
        for (const auto& image : candidates) {
            if (rangeProcessing && (!image.captureTimeFromFilename ||
                                    image.captureTime < pendingRangeFrom_ ||
                                    image.captureTime >= pendingRangeTo_)) continue;
            ++scanned;
            std::string hash;
            try { hash = sha256File(image.path); } catch (...) { ++hashFailures; continue; }
            if (!current.insert(hash).second) { ++duplicateCount; continue; }
            if (sameVersion.count(hash)) ++currentVersion;
            else if (anyVersion.count(hash)) ++otherVersion;
            else ++newCount;
        }
        const QString report = QStringLiteral(
            "Найдено изображений: %1\nНовых: %2\nУже обработано этой конфигурацией: %3\n"
            "Точные дубликаты внутри папки: %4\nВ истории другой версии/параметров: %5\n"
            "Не удалось прочитать/hash: %6\n\n"
            "Идентификация выполняется по SHA-256 содержимого, не по имени файла.")
            .arg(scanned).arg(newCount).arg(currentVersion).arg(duplicateCount).arg(otherVersion)
            .arg(hashFailures);
        QMessageBox::information(this, QStringLiteral("Предварительная проверка"), report);
        QString singleLine = report;
        singleLine.replace('\n', ' ');
        appendLog(singleLine);
    } catch (const std::exception& error) {
        appendLog(QStringLiteral("Предварительный анализ папки не выполнен: ") +
                  QString::fromUtf8(error.what()));
    }

    BatchOptions options;
    options.imagesDir = sourceDir;
    options.outputDir = outputDir;
    options.markedOutputDir = markedOutputDir;
    options.runId = runId;
    options.previewEnabled = previewCheck_->isChecked();
    options.previewEveryN = std::max(1, config.preview.everyN);
    options.lowConfidenceThreshold = window_->settings().quality.lowConfidence;
    options.lowConfidenceRatio = window_->settings().quality.lowConfidenceRatio;
    options.processedHashes = processedHashes;
    options.forceReprocess = forceReprocess;
    options.captureFrom = pendingRangeFrom_;
    options.captureTo = pendingRangeTo_;
    options.requireFilenameCaptureTime = rangeProcessing;
    options.cancel = &cancel_;

    {
        QMutexLocker locker(&mutex_);
        progressCurrent_ = 0;
        progressTotal_ = 0;
        progressProcessed_ = 0;
        progressAlreadyProcessed_ = 0;
        progressSkipped_ = 0;
        progressCars_ = 0;
        progressFile_.clear();
        workerFinished_ = false;
        workerResult_ = BatchResult{};
    }
    cancel_ = false;
    startButton_->setEnabled(false);
    cancelButton_->setEnabled(true);
    previewButton_->setEnabled(false);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressLabel_->setText(QStringLiteral("Подготовка к обработке…"));
    summaryLabel_->setText(QStringLiteral("Запуск: %1").arg(QString::fromUtf8(runId.c_str())));
    logEdit_->clear();
    appendLog(QStringLiteral("Старт обработки. Папка: %1").arg(folderText));
    appendLog(QStringLiteral("Фото с разметкой: %1")
                  .arg(QDir::toNativeSeparators(
                      QString::fromStdString(markedOutputDir.u8string()))));
    appendLog(QStringLiteral("Модель: %1 • confidence=%2 • режим=%3")
                  .arg(modelText)
                  .arg(confidenceSpin_->value(), 0, 'f', 2)
                  .arg(modeCombo_->currentText()));
    if (rangeProcessing) {
        appendLog(QStringLiteral("Обрабатывается только выбранный диапазон по времени из имени файла: %1 — %2.")
                      .arg(QString::fromUtf8(formatDateTimeRu(pendingRangeFrom_).c_str()))
                      .arg(QString::fromUtf8(formatDateTimeRu(pendingRangeTo_ - 1).c_str())));
    }
    if (forceReprocess) {
        appendLog(QStringLiteral("Принудительная повторная обработка: история будет игнорирована."));
    } else if (db == nullptr) {
        appendLog(QStringLiteral("База данных недоступна: проверка уже обработанных фото не выполняется."));
    } else {
        appendLog(QStringLiteral("История: уже обработано %1 фото для этих модели, режима и "
                                 "параметров; совпадения по SHA-256 будут пропущены.")
                      .arg(processedHashes.size()));
    }

    worker_ = std::thread([this, config, options]() {
        BatchOptions localOptions = options;
        localOptions.progress = [this](const BatchProgress& progress) {
            QMutexLocker locker(&mutex_);
            progressCurrent_ = progress.current;
            progressTotal_ = progress.total;
            progressProcessed_ = progress.processed;
            progressAlreadyProcessed_ = progress.alreadyProcessed;
            progressSkipped_ = progress.skipped;
            progressCars_ = progress.cars;
            progressFile_ = QString::fromStdString(progress.filename);
        };
        BatchResult result = BatchProcessor::run(config, localOptions);
        QMutexLocker locker(&mutex_);
        workerResult_ = std::move(result);
        workerFinished_ = true;
    });
}

void ProcessingTab::cancelProcessing() {
    if (worker_.joinable()) {
        cancel_ = true;
        cancelButton_->setEnabled(false);
        progressLabel_->setText(QStringLiteral("Запрошена отмена: завершается текущий кадр…"));
        appendLog(QStringLiteral("Запрошена отмена обработки."));
    }
}

void ProcessingTab::pollWorker() {
    int current = 0;
    int total = 0;
    int processed = 0;
    int alreadyProcessed = 0;
    int skipped = 0;
    QString filename;
    bool finished = false;
    {
        QMutexLocker locker(&mutex_);
        current = progressCurrent_;
        total = progressTotal_;
        processed = progressProcessed_;
        alreadyProcessed = progressAlreadyProcessed_;
        skipped = progressSkipped_;
        filename = progressFile_;
        finished = workerFinished_;
    }
    if (total > 0) {
        progressBar_->setRange(0, total);
        progressBar_->setValue(std::min(current, total));
        progressLabel_->setText(
            QStringLiteral("Проверено %1 из %2 • новых: %3 • уже обработано: %4 • "
                           "пропущено: %5 • текущий кадр: %6")
                .arg(current)
                .arg(total)
                .arg(processed)
                .arg(alreadyProcessed)
                .arg(skipped)
                .arg(filename));
    }
    if (!finished) {
        return;
    }
    BatchResult result;
    {
        QMutexLocker locker(&mutex_);
        result = workerResult_;
        workerFinished_ = false;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    handleFinished(result);
}

void ProcessingTab::handleFinished(const BatchResult& result) {
    startButton_->setEnabled(true);
    cancelButton_->setEnabled(false);
    if (result.cancelled) {
        appendLog(QStringLiteral("Обработка отменена пользователем. Новых кадров: %1, уже "
                                 "обработано: %2, пропущено: %3.")
                      .arg(result.processed)
                      .arg(result.alreadyProcessed)
                      .arg(result.skipped));
    } else if (!result.success) {
        appendLog(QStringLiteral("Ошибка обработки: %1").arg(QString::fromUtf8(result.error.c_str())));
    }
    for (const auto& error : result.errors) {
        appendLog(QStringLiteral("Предупреждение: %1").arg(QString::fromUtf8(error.c_str())));
    }

    const int total = std::max(1, result.imagesFound);
    const int checked = std::min(result.imagesFound,
                                 result.processed + result.alreadyProcessed + result.skipped);
    progressBar_->setRange(0, total);
    progressBar_->setValue(checked);
    progressLabel_->setText(
        QStringLiteral("Завершено: новых %1 • уже обработано %2 • пропущено %3 (всего %4)")
            .arg(result.processed)
            .arg(result.alreadyProcessed)
            .arg(result.skipped)
            .arg(result.imagesFound));
    summaryLabel_->setText(
        QStringLiteral("Запуск %1 • новых: %2 • уже обработано: %3 • пропущено: %4 • "
                       "треков создано: %5 • время: %6 с • модель: %7")
            .arg(QString::fromStdString(result.runId))
            .arg(result.processed)
            .arg(result.alreadyProcessed)
            .arg(result.skipped)
            .arg(result.tracksCreated)
            .arg(result.elapsedSeconds, 0, 'f', 1)
            .arg(QString::fromUtf8(result.modelInfo.c_str())));
    appendLog(QStringLiteral("Итог: новых %1, уже обработано %2, пропущено %3 (всего %4).")
                  .arg(result.processed)
                  .arg(result.alreadyProcessed)
                  .arg(result.skipped)
                  .arg(result.imagesFound));
    if (result.processed == 0 && result.alreadyProcessed > 0 && !result.cancelled) {
        appendLog(QStringLiteral("Все фотографии уже обработаны с этими настройками. Для повтора "
                                 "включите «Принудительно повторно обработать»."));
    }
    fillResults(result);
    previewButton_->setEnabled(std::filesystem::exists(pendingMarkedOutputDir_));
    if (!result.previewFiles.empty()) {
        appendLog(QStringLiteral("Фото с разметкой сохранены: %1 (файлов: %2)")
                      .arg(QDir::toNativeSeparators(QString::fromStdString(
                          pendingMarkedOutputDir_.u8string())))
                      .arg(result.previewFiles.size()));
    }

    // Persist batch, detector version and observations into SQLite history.
    Database* db = window_->database();
    const bool replaceCanCommit = !pendingReplaceRange_ ||
        (result.success && !result.cancelled && result.skipped == 0 && result.errors.empty());
    if (result.processed > 0 && db != nullptr && replaceCanCommit) {
        try {
            DetectorVersion version;
            version.name = pendingModelPath_.filename().u8string() +
                           " | conf " + std::to_string(pendingConfidence_).substr(0, 4) + " | " +
                           pendingMode_.toStdString();
            version.path = pendingModelPath_.u8string();
            version.paramsJson = pendingParamsJson_;
            version.sha256 = pendingVersionSha_.empty()
                                 ? detectorVersionSha(pendingModelDigest_, pendingParamsJson_)
                                 : pendingVersionSha_;
            version.qualityNote = window_->settings().quality.detectorNote;
            version.createdAt = formatIso(now());

            const std::string batchStatus =
                result.cancelled ? "cancelled" : (result.success ? "completed" : "failed");
            db->exec("BEGIN IMMEDIATE;");
            try {
                const int versionId = pendingDetectorVersionId_ > 0
                                          ? pendingDetectorVersionId_
                                          : db->upsertDetectorVersion(version);
                BatchRecord batch;
                batch.startedAt = formatIso(
                    static_cast<std::time_t>(runStarted_.toSecsSinceEpoch()));
                batch.sourceDir = pendingSourceDir_.u8string();
                batch.outputDir = pendingOutputDir_.u8string();
                batch.detectorVersionId = versionId;
                batch.status = batchStatus;
                batch.imagesTotal = result.imagesFound;
                batch.imagesProcessed = result.processed;
                batch.imagesSkipped = result.alreadyProcessed + result.skipped;
                batch.modelInfo = result.modelInfo;
                batch.note = "GUI processing run: новых " + std::to_string(result.processed) +
                             ", уже обработано " + std::to_string(result.alreadyProcessed) +
                             ", пропущено " + std::to_string(result.skipped);
                if (pendingRangeFrom_ > 0) {
                    batch.note += "; диапазон [" + formatIso(pendingRangeFrom_) + ", " +
                                  formatIso(pendingRangeTo_) + ")";
                    if (pendingReplaceRange_) batch.note += "; атомарная замена диапазона";
                }
                const int batchId = db->beginBatch(batch);

                std::vector<FrameObservation> rangeRows;
                rangeRows.reserve(result.frames.size());
                for (const auto& frame : result.frames) {
                    FrameObservation observation;
                    observation.imageName = frame.imageName;
                    observation.imagePath = frame.imagePath;
                    observation.capturedAt = frame.capturedAt;
                    observation.capturedEpoch = frame.capturedEpoch;
                    observation.total = frame.total;
                    observation.excluded = frame.excluded;
                    observation.outside = frame.outside;
                    observation.zoneCounts = frame.zoneCounts;
                    observation.meanConfidence = frame.meanConfidence;
                    observation.lowConfidenceRatio = frame.lowConfidenceRatio;
                    observation.qualityFlags = frame.qualityFlags;
                    observation.imageSha256 = frame.imageSha256;
                    observation.processingMode = frame.processingMode;
                    rangeRows.push_back(std::move(observation));
                }
                if (pendingReplaceRange_) {
                    db->replaceObservationRange(pendingRangeFrom_, pendingRangeTo_, versionId,
                                                batchId, rangeRows);
                } else {
                    for (const auto& observation : rangeRows) {
                        db->upsertObservation(observation, batchId, versionId);
                    }
                }
                db->finishBatch(batchId, batchStatus, result.processed,
                                result.alreadyProcessed + result.skipped,
                                "Автоматически сохранено из GUI");
                if (result.processed > 0) {
                    db->setActiveDetectorVersion(versionId);
                }
                db->exec("COMMIT;");
            } catch (...) {
                try {
                    db->exec("ROLLBACK;");
                } catch (...) {
                }
                throw;
            }
            appendLog(QStringLiteral("Результаты сохранены в историю SQLite (%1 кадров).")
                          .arg(result.processed));
            window_->notifyDataChanged();
        } catch (const std::exception& error) {
            appendLog(QStringLiteral("Не удалось сохранить результаты в БД: ") +
                      QString::fromUtf8(error.what()));
        }
    } else if (db == nullptr && result.processed > 0) {
        appendLog(QStringLiteral("База данных недоступна: результаты не сохранены в историю."));
    } else if (pendingReplaceRange_ && !replaceCanCommit) {
        appendLog(QStringLiteral("Замена отменена: есть ошибки/пропуски, старые записи оставлены без изменений."));
    }
    pendingRangeFrom_ = 0;
    pendingRangeTo_ = 0;
    pendingReplaceRange_ = false;
    pendingSelectedParamsJson_.clear();
    pendingDetectorVersionId_ = 0;
}

void ProcessingTab::processRange(const std::filesystem::path& folder, std::time_t from,
                                 std::time_t to, bool replaceExisting, int detectorVersionId) {
    if (worker_.joinable()) {
        QMessageBox::information(this, QStringLiteral("Обработка уже выполняется"),
                                 QStringLiteral("Дождитесь завершения текущего запуска."));
        return;
    }
    folderEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(folder.u8string())));
    pendingRangeFrom_ = from;
    pendingRangeTo_ = to;
    pendingReplaceRange_ = replaceExisting;
    forceCheck_->setChecked(replaceExisting);
    pendingDetectorVersionId_ = detectorVersionId;
    pendingSelectedParamsJson_.clear();
    if (detectorVersionId > 0 && window_->database() != nullptr) {
        const auto version = window_->database()->detectorVersion(detectorVersionId);
        if (version) {
            std::filesystem::path model = std::filesystem::u8path(version->path);
            if (model.is_relative()) model = window_->settings().rootDir / model;
            modelEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(model.u8string())));
            pendingSelectedParamsJson_ = version->paramsJson;
            if (const auto value = jsonNumber(version->paramsJson, "confidence")) confidenceSpin_->setValue(*value);
            if (const auto value = jsonStringValue(version->paramsJson, "mode")) {
                const int index = modeCombo_->findText(QString::fromStdString(*value));
                if (index >= 0) modeCombo_->setCurrentIndex(index);
            }
        }
    }
    startProcessing();
}

void ProcessingTab::fillResults(const BatchResult& result) {
    resultTable_->clearContents();
    resultTable_->setRowCount(static_cast<int>(result.frames.size()));
    for (int row = 0; row < static_cast<int>(result.frames.size()); ++row) {
        const auto& frame = result.frames[static_cast<std::size_t>(row)];
        QStringList zoneParts;
        for (const auto& [name, count] : frame.zoneCounts) {
            zoneParts << QStringLiteral("%1: %2").arg(QString::fromStdString(name)).arg(count);
        }
        const QString timeText = frame.capturedEpoch > 0
                                     ? QString::fromUtf8(formatDateTimeRu(frame.capturedEpoch).c_str())
                                     : QString::fromStdString(frame.capturedAt);
        setCell(resultTable_, row, 0, QString::fromStdString(frame.imageName));
        setCell(resultTable_, row, 1, timeText);
        setCell(resultTable_, row, 2, QString::number(frame.total), Qt::AlignRight | Qt::AlignVCenter);
        setCell(resultTable_, row, 3, zoneParts.join(QStringLiteral("; ")));
        setCell(resultTable_, row, 4,
                frame.meanConfidence > 0.0 ? formatCount(frame.meanConfidence, 2)
                                           : QStringLiteral("—"),
                Qt::AlignRight | Qt::AlignVCenter);
        setCell(resultTable_, row, 5, flagsToText(frame.qualityFlags));
    }
}

void ProcessingTab::openOutputFolder() {
    if (pendingMarkedOutputDir_.empty()) {
        return;
    }
    QDesktopServices::openUrl(
        QUrl::fromLocalFile(QString::fromStdString(pendingMarkedOutputDir_.u8string())));
}

void ProcessingTab::refresh() {
    refreshVersions();
}

void ProcessingTab::refreshVersions() {
    versions_ = window_->detectorVersions();
    const int previousA = compareACombo_->currentData().toInt();
    const int previousB = compareBCombo_->currentData().toInt();
    compareACombo_->clear();
    compareBCombo_->clear();
    for (const auto& version : versions_) {
        const QString label = QStringLiteral("%1 (версия #%2)")
                                  .arg(QString::fromStdString(version.name))
                                  .arg(version.id);
        compareACombo_->addItem(label, version.id);
        compareBCombo_->addItem(label, version.id);
    }
    if (versions_.empty()) {
        compareLabel_->setText(QStringLiteral("В базе пока нет версий детектора."));
        styleBanner(compareLabel_, "info");
        return;
    }
    const int indexA = compareACombo_->findData(previousA);
    const int indexB = compareBCombo_->findData(previousB);
    if (versions_.size() >= 2 && indexA >= 0 && indexB >= 0 && indexA != indexB) {
        compareACombo_->setCurrentIndex(indexA);
        compareBCombo_->setCurrentIndex(indexB);
    } else if (versions_.size() >= 2) {
        // A new version was added (or both selectors pointed to the same one):
        // compare the previous version with the latest one by default.
        compareACombo_->setCurrentIndex(compareACombo_->count() - 2);
        compareBCombo_->setCurrentIndex(compareBCombo_->count() - 1);
    } else {
        compareACombo_->setCurrentIndex(0);
        compareBCombo_->setCurrentIndex(0);
    }
    if (versions_.size() < 2) {
        compareLabel_->setText(QStringLiteral("Доступна одна версия детектора. Обработайте "
                                              "фотографии другой моделью или с другими параметрами, "
                                              "чтобы сравнить версии."));
        styleBanner(compareLabel_, "info");
    } else if (previousA <= 0 || previousB <= 0) {
        compareLabel_->setText(QStringLiteral("Выберите две версии и нажмите «Сравнить». Сравнение "
                                              "идёт по общим кадрам (имя файла + время съёмки)."));
        styleBanner(compareLabel_, "info");
    }
}

void ProcessingTab::compareVersions() {
    Database* db = window_->database();
    if (db == nullptr) {
        compareLabel_->setText(QStringLiteral("База данных недоступна."));
        styleBanner(compareLabel_, "critical");
        return;
    }
    const int idA = compareACombo_->currentData().toInt();
    const int idB = compareBCombo_->currentData().toInt();
    if (idA <= 0 || idB <= 0) {
        compareLabel_->setText(QStringLiteral("Выберите две версии детектора."));
        styleBanner(compareLabel_, "warning");
        return;
    }
    if (idA == idB) {
        compareLabel_->setText(QStringLiteral("Выберите две разные версии детектора."));
        styleBanner(compareLabel_, "warning");
        return;
    }
    try {
        const auto comparison = db->compareDetectorVersions(idA, idB);
        QStringList parts;
        parts << QStringLiteral("Общих кадров: %1 (в A всего: %2, в B всего: %3)")
                     .arg(comparison.commonFrames)
                     .arg(comparison.framesA)
                     .arg(comparison.framesB);
        if (comparison.commonFrames > 0) {
            parts << QStringLiteral("Среднее авто: A = %1, B = %2")
                         .arg(formatCount(comparison.meanTotalA))
                         .arg(formatCount(comparison.meanTotalB));
            parts << QStringLiteral("Среднее |A − B|: %1 авто; среднее (A − B): %2")
                         .arg(formatCount(comparison.meanAbsDiff))
                         .arg(formatCount(comparison.meanSignedDiff));
            QStringList zoneParts;
            for (const auto& [zone, diff] : comparison.zoneMeanAbsDiff) {
                zoneParts << QStringLiteral("%1: %2")
                                 .arg(QString::fromStdString(zone))
                                 .arg(formatCount(diff));
            }
            if (!zoneParts.isEmpty()) {
                parts << QStringLiteral("Среднее |Δ| по зонам: %1")
                             .arg(zoneParts.join(QStringLiteral(", ")));
            }
        } else {
            parts << QStringLiteral("У версий нет общих кадров — прямое сопоставление по кадрам "
                                    "невозможно.");
        }
        compareLabel_->setText(parts.join(QStringLiteral(". ")) + ".");
        styleBanner(compareLabel_, comparison.commonFrames > 0 ? "info" : "warning");
    } catch (const std::exception& error) {
        compareLabel_->setText(QStringLiteral("Ошибка сравнения: %1") +
                               QString::fromUtf8(error.what()));
        styleBanner(compareLabel_, "critical");
    }
}

void ProcessingTab::importCsv() {
    Database* db = window_->database();
    if (db == nullptr) {
        appendLog(QStringLiteral("База данных недоступна: импорт невозможен."));
        return;
    }
    const QString start = folderEdit_->text().isEmpty()
                              ? QString::fromStdString(window_->settings().rootDir.u8string())
                              : folderEdit_->text();
    const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Импорт occupancy.csv"),
                                                      start, QStringLiteral("CSV (*.csv);;Все файлы (*)"));
    if (file.isEmpty()) {
        return;
    }
    ImportOptions options;
    options.csvPath = std::filesystem::u8path(file.toUtf8().constData());
    const std::filesystem::path parent = options.csvPath.parent_path();
    const std::filesystem::path detections = parent / "detections.csv";
    if (std::filesystem::exists(detections)) {
        options.detectionsPath = detections;
    }
    options.label = "Импорт: " + parent.filename().u8string();
    options.qualityNote = window_->settings().quality.detectorNote;
    options.modelParamsJson = "{\"source\":\"occupancy.csv\"}";
    options.makeActive = true;

    appendLog(QStringLiteral("Импорт CSV: %1").arg(QDir::toNativeSeparators(file)));
    const ImportResult result = importOccupancyCsv(*db, window_->settings(), options);
    if (!result.ok) {
        appendLog(QStringLiteral("Ошибка импорта: %1") + QString::fromUtf8(result.error.c_str()));
        progressLabel_->setText(QStringLiteral("Импорт не выполнен: ") +
                                QString::fromUtf8(result.error.c_str()));
        return;
    }
    appendLog(QStringLiteral("Импорт завершён: прочитано строк %1, импортировано кадров %2, "
                             "обновлено дублей %3, пропущено %4, версия детектора #%5.")
                  .arg(result.rowsRead)
                  .arg(result.framesImported)
                  .arg(result.duplicatesUpdated)
                  .arg(result.skipped)
                  .arg(result.detectorVersionId));
    for (const auto& warning : result.warnings) {
        appendLog(QStringLiteral("Предупреждение: %1").arg(QString::fromUtf8(warning.c_str())));
    }
    progressLabel_->setText(
        QStringLiteral("Импортировано кадров: %1 (дублей обновлено: %2), версия #%3")
            .arg(result.framesImported)
            .arg(result.duplicatesUpdated)
            .arg(result.detectorVersionId));
    summaryLabel_->setText(QStringLiteral("Импорт истории из %1: кадров %2, пропущено %3")
                               .arg(QFileInfo(file).fileName())
                               .arg(result.framesImported)
                               .arg(result.skipped));
    window_->notifyDataChanged();
}

}  // namespace parking::ui
