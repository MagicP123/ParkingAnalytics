#include "parking/ui/Widgets.hpp"

#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLayoutItem>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <cmath>
#include <cstdlib>
#include <QStyle>

namespace parking::ui {

QString appStyleSheet() {
    return QStringLiteral(R"QSS(
QMainWindow, QWidget#appRoot {
    background: #f3f5f9;
}
QWidget {
    font-family: "Segoe UI", "Noto Sans", sans-serif;
    font-size: 13px;
    color: #1f2937;
}
QFrame#headerBar {
    background: #ffffff;
    border-bottom: 1px solid #e5e7eb;
}
QLabel#appTitle {
    font-size: 20px;
    font-weight: 700;
    color: #0f172a;
}
QLabel#appSubtitle {
    font-size: 12px;
    color: #64748b;
}
QLabel#headerStatus {
    font-size: 12px;
    color: #334155;
    background: #eef2f7;
    border-radius: 8px;
    padding: 6px 10px;
}
QLabel#dbBadgeOk {
    font-size: 12px;
    font-weight: 600;
    color: #166534;
    background: #dcfce7;
    border-radius: 8px;
    padding: 6px 10px;
}
QLabel#dbBadgeError {
    font-size: 12px;
    font-weight: 600;
    color: #991b1b;
    background: #fee2e2;
    border-radius: 8px;
    padding: 6px 10px;
}
QTabWidget::pane {
    border: none;
    background: transparent;
    top: 0px;
}
QTabBar::tab {
    background: transparent;
    padding: 9px 18px;
    margin-right: 4px;
    border-radius: 8px;
    color: #475569;
    font-weight: 600;
}
QTabBar::tab:selected {
    background: #2563eb;
    color: #ffffff;
}
QTabBar::tab:hover:!selected {
    background: #e2e8f0;
}
QFrame#card, QFrame#panel {
    background: #ffffff;
    border: 1px solid #e5e7eb;
    border-radius: 12px;
}
QLabel#statTitle {
    font-size: 12px;
    font-weight: 600;
    color: #64748b;
}
QLabel#statValue {
    font-size: 26px;
    font-weight: 700;
    color: #0f172a;
}
QLabel#statCaption {
    font-size: 11px;
    color: #64748b;
}
QLabel#sectionTitle {
    font-size: 14px;
    font-weight: 700;
    color: #0f172a;
}
QLabel#muted {
    font-size: 12px;
    color: #64748b;
}
QLabel#bannerWarn {
    background: #fff7ed;
    border: 1px solid #fed7aa;
    border-radius: 8px;
    padding: 8px 10px;
    color: #9a3412;
    font-size: 12px;
}
QLabel#bannerInfo {
    background: #eff6ff;
    border: 1px solid #bfdbfe;
    border-radius: 8px;
    padding: 8px 10px;
    color: #1e40af;
    font-size: 12px;
}
QLabel#bannerCritical {
    background: #fef2f2;
    border: 1px solid #fecaca;
    border-radius: 8px;
    padding: 8px 10px;
    color: #991b1b;
    font-size: 12px;
}
QLabel#bannerOk {
    background: #f0fdf4;
    border: 1px solid #bbf7d0;
    border-radius: 8px;
    padding: 8px 10px;
    color: #166534;
    font-size: 12px;
}
QLabel#resultValue {
    font-size: 30px;
    font-weight: 700;
    color: #1d4ed8;
}
QLabel#resultCaption {
    font-size: 12px;
    color: #475569;
}
QPushButton {
    background: #2563eb;
    color: #ffffff;
    border: none;
    border-radius: 8px;
    padding: 7px 14px;
    font-weight: 600;
    min-height: 20px;
}
QPushButton:hover {
    background: #1d4ed8;
}
QPushButton:pressed {
    background: #1e40af;
}
QPushButton:disabled {
    background: #bfdbfe;
    color: #eff6ff;
}
QPushButton#secondaryButton {
    background: #eef2f7;
    color: #1f2937;
}
QPushButton#secondaryButton:hover {
    background: #e2e8f0;
}
QPushButton#dangerButton {
    background: #fee2e2;
    color: #991b1b;
}
QPushButton#dangerButton:hover {
    background: #fecaca;
}
QLineEdit, QComboBox, QDateTimeEdit, QDateEdit, QTimeEdit, QDoubleSpinBox, QSpinBox {
    background: #ffffff;
    border: 1px solid #cbd5e1;
    border-radius: 7px;
    padding: 5px 8px;
    min-height: 22px;
    selection-background-color: #bfdbfe;
}
QLineEdit:focus, QComboBox:focus, QDateTimeEdit:focus, QDateEdit:focus,
QDoubleSpinBox:focus, QSpinBox:focus {
    border: 1px solid #2563eb;
}
QComboBox::drop-down {
    border: none;
    width: 22px;
}
QComboBox QAbstractItemView {
    background: #ffffff;
    border: 1px solid #cbd5e1;
    selection-background-color: #dbeafe;
    selection-color: #1e3a8a;
}
QCheckBox {
    spacing: 6px;
}
QTableWidget {
    background: #ffffff;
    border: none;
    gridline-color: #eef2f7;
    selection-background-color: #dbeafe;
    selection-color: #1e3a8a;
    alternate-background-color: #f8fafc;
}
QHeaderView::section {
    background: #f8fafc;
    border: none;
    border-bottom: 1px solid #e5e7eb;
    padding: 6px 8px;
    font-weight: 600;
    color: #475569;
}
QProgressBar {
    border: none;
    border-radius: 7px;
    background: #e2e8f0;
    height: 16px;
    text-align: center;
    font-size: 11px;
    color: #0f172a;
}
QProgressBar::chunk {
    border-radius: 7px;
    background: #2563eb;
}
QPlainTextEdit {
    background: #0f172a;
    color: #e2e8f0;
    border: 1px solid #1e293b;
    border-radius: 8px;
    font-family: "Cascadia Mono", "Consolas", monospace;
    font-size: 11px;
    padding: 6px;
}
QScrollArea {
    border: none;
    background: transparent;
}
QScrollBar:vertical {
    background: transparent;
    width: 10px;
    margin: 2px;
}
QScrollBar::handle:vertical {
    background: #cbd5e1;
    border-radius: 5px;
    min-height: 30px;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
QScrollBar:horizontal {
    background: transparent;
    height: 10px;
    margin: 2px;
}
QScrollBar::handle:horizontal {
    background: #cbd5e1;
    border-radius: 5px;
    min-width: 30px;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    width: 0px;
}
QStatusBar {
    background: #ffffff;
    border-top: 1px solid #e5e7eb;
}
)QSS");
}

QString formatCount(double value, int decimals) {
    if (!std::isfinite(value)) {
        return "—";
    }
    return QString::number(value, 'f', decimals).replace('.', ',');
}

QString formatPercent(double value, int decimals) {
    if (!std::isfinite(value)) {
        return "—";
    }
    return formatCount(value, decimals) + " %";
}

QString formatInteger(double value) {
    if (!std::isfinite(value)) {
        return "—";
    }
    return QString::number(std::llround(value));
}

QFrame* makeCard(QWidget* parent, const QString& objectName) {
    auto* frame = new QFrame(parent);
    frame->setObjectName(objectName);
    return frame;
}

QFrame* makeStatCard(QWidget* parent, const QString& title, QLabel*& valueLabel,
                     QLabel*& captionLabel) {
    QFrame* card = makeCard(parent);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(4);

    auto* titleLabel = new QLabel(title, card);
    titleLabel->setObjectName("statTitle");
    layout->addWidget(titleLabel);

    valueLabel = new QLabel("—", card);
    valueLabel->setObjectName("statValue");
    layout->addWidget(valueLabel);

    captionLabel = new QLabel(QString(), card);
    captionLabel->setObjectName("statCaption");
    captionLabel->setWordWrap(true);
    layout->addWidget(captionLabel);

    return card;
}

QLabel* makeSectionTitle(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName("sectionTitle");
    return label;
}

QLabel* makeMutedLabel(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName("muted");
    label->setWordWrap(true);
    return label;
}

void styleBanner(QLabel* label, const QString& severity) {
    if (severity == "critical") {
        label->setObjectName("bannerCritical");
    } else if (severity == "info") {
        label->setObjectName("bannerInfo");
    } else if (severity == "ok") {
        label->setObjectName("bannerOk");
    } else {
        label->setObjectName("bannerWarn");
    }
    label->style()->unpolish(label);
    label->style()->polish(label);
    label->update();
}

QLabel* makeBanner(const QString& text, const QString& severity, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    styleBanner(label, severity);
    return label;
}

void clearLayout(QVBoxLayout* layout) {
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->deleteLater();
        }
        delete item;
    }
}

void configureTable(QWidget* tableWidget) {
    auto* table = qobject_cast<QTableWidget*>(tableWidget);
    if (table == nullptr) {
        return;
    }
    table->setAlternatingRowColors(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setShowGrid(false);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(26);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setHighlightSections(false);
    table->setFocusPolicy(Qt::NoFocus);
}

}  // namespace parking::ui
