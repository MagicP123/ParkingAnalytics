#ifndef PARKING_UI_CHARTS_HPP
#define PARKING_UI_CHARTS_HPP

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

namespace parking::ui {

class LineChartWidget : public QWidget {
public:
    explicit LineChartWidget(QWidget* parent = nullptr);

    void setTitle(const QString& title);
    void setUnit(const QString& unit);
    void setPlaceholder(const QString& text);
    void setTimeSeries(const QVector<QDateTime>& times, const QVector<double>& values,
                       const QVector<double>& lower = {}, const QVector<double>& upper = {});
    void clear();

    QSize sizeHint() const override { return QSize(520, 250); }
    QSize minimumSizeHint() const override { return QSize(280, 180); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString title_;
    QString unit_;
    QString placeholder_ = "Нет данных для отображения";
    QVector<QDateTime> times_;
    QVector<double> values_;
    QVector<double> lower_;
    QVector<double> upper_;
};

class BarChartWidget : public QWidget {
public:
    explicit BarChartWidget(QWidget* parent = nullptr);

    void setTitle(const QString& title);
    void setUnit(const QString& unit);
    void setPlaceholder(const QString& text);
    void setBars(const QStringList& labels, const QVector<double>& values);
    void clear();

    QSize sizeHint() const override { return QSize(520, 230); }
    QSize minimumSizeHint() const override { return QSize(280, 170); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString title_;
    QString unit_;
    QString placeholder_ = "Нет данных для отображения";
    QStringList labels_;
    QVector<double> values_;
};

}  // namespace parking::ui

#endif
