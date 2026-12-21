#ifndef PARKING_UI_WIDGETS_HPP
#define PARKING_UI_WIDGETS_HPP

#include <QString>

class QFrame;
class QLabel;
class QVBoxLayout;
class QWidget;

namespace parking::ui {

QString appStyleSheet();
QString formatCount(double value, int decimals = 1);
QString formatPercent(double value, int decimals = 1);
QString formatInteger(double value);

QFrame* makeCard(QWidget* parent, const QString& objectName = "card");
QFrame* makeStatCard(QWidget* parent, const QString& title, QLabel*& valueLabel,
                     QLabel*& captionLabel);
QLabel* makeSectionTitle(const QString& text, QWidget* parent = nullptr);
QLabel* makeMutedLabel(const QString& text, QWidget* parent = nullptr);
QLabel* makeBanner(const QString& text, const QString& severity = "warning",
                   QWidget* parent = nullptr);
void styleBanner(QLabel* label, const QString& severity);
void clearLayout(QVBoxLayout* layout);
void configureTable(QWidget* table);

}  // namespace parking::ui

#endif
