#include "parking/ui/Charts.hpp"

#include <QFontMetrics>
#include <QLinearGradient>
#include <QPair>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>

#include <algorithm>
#include <cmath>

namespace parking::ui {
namespace {

const QColor kBackground(255, 255, 255);
const QColor kBorder(229, 231, 235);
const QColor kGrid(238, 242, 247);
const QColor kText(17, 24, 39);
const QColor kMuted(107, 114, 128);
const QColor kLine(37, 99, 235);
const QColor kBar(59, 130, 246);
const QColor kBarMax(29, 78, 216);

double niceCeil(double value) {
    if (!std::isfinite(value) || value <= 0.0) {
        return 1.0;
    }
    const double exponent = std::floor(std::log10(value));
    const double power = std::pow(10.0, exponent);
    double fraction = value / power;
    // Values are chosen so the four Y-axis intervals remain readable integers
    // for the usual 0..100 count and percent ranges.
    static constexpr double kSteps[] = {1.0, 1.2, 1.4, 1.6, 1.8, 2.0, 2.4, 2.8,
                                        3.2, 3.6, 4.0, 4.8, 5.6, 6.4, 7.2, 8.0, 9.6, 10.0};
    for (const double step : kSteps) {
        if (fraction <= step + 1e-9) {
            return step * power;
        }
    }
    return 10.0 * power;
}

QString tickText(double value, double maxValue) {
    if (maxValue >= 50.0) {
        return QString::number(value, 'f', 0);
    }
    if (maxValue >= 5.0) {
        return QString::number(value, 'f', 1).replace('.', ',');
    }
    return QString::number(value, 'f', 2).replace('.', ',');
}

void drawChartFrame(QPainter& painter, const QRect& rect, const QString& title, const QString& unit) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(kBorder, 1.0));
    painter.setBrush(kBackground);
    painter.drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), 12.0, 12.0);

    QFont titleFont = painter.font();
    titleFont.setPointSize(10);
    titleFont.setBold(true);
    painter.setFont(titleFont);
    painter.setPen(kText);
    painter.drawText(QRectF(16.0, 10.0, rect.width() - 120.0, 24.0),
                     Qt::AlignLeft | Qt::AlignVCenter, title);

    if (!unit.isEmpty()) {
        QFont unitFont = painter.font();
        unitFont.setPointSize(8);
        unitFont.setBold(false);
        painter.setFont(unitFont);
        painter.setPen(kMuted);
        painter.drawText(QRectF(rect.width() - 120.0, 10.0, 104.0, 24.0),
                         Qt::AlignRight | Qt::AlignVCenter, unit);
    }
}

void drawEmptyState(QPainter& painter, const QRect& rect, const QString& text) {
    QFont font = painter.font();
    font.setPointSize(9);
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(kMuted);
    painter.drawText(QRectF(16.0, 44.0, rect.width() - 32.0, rect.height() - 60.0),
                     Qt::AlignCenter | Qt::TextWordWrap, text);
}

void drawYAxis(QPainter& painter, const QRectF& plot, double maxValue) {
    QFont font = painter.font();
    font.setPointSize(8);
    font.setBold(false);
    painter.setFont(font);
    constexpr int steps = 4;
    for (int i = 0; i <= steps; ++i) {
        const double value = maxValue * static_cast<double>(i) / static_cast<double>(steps);
        const double y = plot.bottom() - plot.height() * static_cast<double>(i) / static_cast<double>(steps);
        painter.setPen(QPen(i == 0 ? QColor(209, 213, 219) : kGrid, 1.0));
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        painter.setPen(kMuted);
        painter.drawText(QRectF(4.0, y - 9.0, plot.left() - 10.0, 18.0),
                         Qt::AlignRight | Qt::AlignVCenter, tickText(value, maxValue));
    }
}

}  // namespace

LineChartWidget::LineChartWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void LineChartWidget::setTitle(const QString& title) {
    title_ = title;
    update();
}

void LineChartWidget::setUnit(const QString& unit) {
    unit_ = unit;
    update();
}

void LineChartWidget::setPlaceholder(const QString& text) {
    placeholder_ = text;
    update();
}

void LineChartWidget::setTimeSeries(const QVector<QDateTime>& times, const QVector<double>& values,
                                    const QVector<double>& lower, const QVector<double>& upper) {
    times_ = times;
    values_ = values;
    lower_ = lower;
    upper_ = upper;
    update();
}

void LineChartWidget::clear() {
    times_.clear();
    values_.clear();
    lower_.clear();
    upper_.clear();
    update();
}

void LineChartWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect rect = this->rect();
    drawChartFrame(painter, rect, title_, unit_);

    if (values_.isEmpty() || times_.size() != values_.size()) {
        drawEmptyState(painter, rect, placeholder_);
        return;
    }

    const QRectF plot(62.0, 46.0, rect.width() - 82.0, rect.height() - 78.0);
    if (plot.width() <= 10.0 || plot.height() <= 10.0) {
        return;
    }

    const qint64 firstTime = times_.front().toSecsSinceEpoch();
    const qint64 lastTime = times_.back().toSecsSinceEpoch();
    const double span = static_cast<double>(std::max<qint64>(1, lastTime - firstTime));

    double maxValue = 0.0;
    for (const double value : values_) {
        if (std::isfinite(value)) {
            maxValue = std::max(maxValue, value);
        }
    }
    for (const double value : upper_) {
        if (std::isfinite(value)) {
            maxValue = std::max(maxValue, value);
        }
    }
    const double axisMax = niceCeil(maxValue * 1.08);
    drawYAxis(painter, plot, axisMax);

    auto mapX = [&](qint64 time) {
        return plot.left() +
               (static_cast<double>(time - firstTime) / span) * plot.width();
    };
    auto mapY = [&](double value) {
        return plot.bottom() - std::clamp(value / axisMax, 0.0, 1.0) * plot.height();
    };

    // X axis tick labels.
    QFont font = painter.font();
    font.setPointSize(8);
    font.setBold(false);
    painter.setFont(font);
    const QString format = span <= 2.0 * 86400.0 ? "HH:mm" : (span <= 90.0 * 86400.0 ? "dd.MM" : "dd.MM.yy");
    constexpr int xTicks = 5;
    constexpr double tickWidth = 66.0;
    for (int i = 0; i <= xTicks; ++i) {
        const qint64 time = firstTime + static_cast<qint64>(span * static_cast<double>(i) / xTicks);
        const double x = plot.left() + plot.width() * static_cast<double>(i) / xTicks;
        painter.setPen(kMuted);
        const QString label = QDateTime::fromSecsSinceEpoch(time).toString(format);
        if (i == 0) {
            painter.drawText(QRectF(plot.left(), plot.bottom() + 6.0, tickWidth, 16.0),
                             Qt::AlignLeft | Qt::AlignVCenter, label);
        } else if (i == xTicks) {
            painter.drawText(QRectF(plot.right() - tickWidth, plot.bottom() + 6.0, tickWidth, 16.0),
                             Qt::AlignRight | Qt::AlignVCenter, label);
        } else {
            painter.drawText(QRectF(x - tickWidth / 2.0, plot.bottom() + 6.0, tickWidth, 16.0),
                             Qt::AlignHCenter | Qt::AlignVCenter, label);
        }
    }

    QVector<QPointF> points;
    points.reserve(values_.size());
    for (int i = 0; i < values_.size(); ++i) {
        points.push_back(QPointF(mapX(times_[i].toSecsSinceEpoch()),
                                 mapY(std::max(0.0, values_[i]))));
    }

    // Split the series at unusually large time gaps so missing intervals are
    // not connected by a misleading straight line.
    QVector<qint64> deltas;
    for (int i = 1; i < times_.size(); ++i) {
        const qint64 delta = times_[i].toSecsSinceEpoch() - times_[i - 1].toSecsSinceEpoch();
        if (delta > 0) {
            deltas.push_back(delta);
        }
    }
    qint64 gapThreshold = 0;
    if (deltas.size() >= 3) {
        std::sort(deltas.begin(), deltas.end());
        gapThreshold = deltas[deltas.size() / 2] * 3;
    }
    QVector<QPair<int, int>> segments;
    int segmentStart = 0;
    for (int i = 1; i < times_.size(); ++i) {
        const qint64 delta = times_[i].toSecsSinceEpoch() - times_[i - 1].toSecsSinceEpoch();
        if (gapThreshold > 0 && delta > gapThreshold) {
            segments.push_back(qMakePair(segmentStart, i - 1));
            segmentStart = i;
        }
    }
    segments.push_back(qMakePair(segmentStart, static_cast<int>(times_.size()) - 1));

    // Uncertainty band per continuous segment.
    if (lower_.size() == values_.size() && upper_.size() == values_.size()) {
        for (const auto& segment : segments) {
            if (segment.second <= segment.first) {
                continue;
            }
            QPolygonF band;
            for (int i = segment.first; i <= segment.second; ++i) {
                band << QPointF(mapX(times_[i].toSecsSinceEpoch()),
                                mapY(std::max(0.0, upper_[i])));
            }
            for (int i = segment.second; i >= segment.first; --i) {
                band << QPointF(mapX(times_[i].toSecsSinceEpoch()),
                                mapY(std::max(0.0, lower_[i])));
            }
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(37, 99, 235, 38));
            painter.drawPolygon(band);
        }
    }

    // Area fill and line per continuous segment.
    for (const auto& segment : segments) {
        if (segment.second <= segment.first) {
            continue;
        }
        QPainterPath area;
        area.moveTo(points[segment.first].x(), plot.bottom());
        for (int i = segment.first; i <= segment.second; ++i) {
            area.lineTo(points[i]);
        }
        area.lineTo(points[segment.second].x(), plot.bottom());
        area.closeSubpath();
        QLinearGradient gradient(0.0, plot.top(), 0.0, plot.bottom());
        gradient.setColorAt(0.0, QColor(37, 99, 235, 55));
        gradient.setColorAt(1.0, QColor(37, 99, 235, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(gradient);
        painter.drawPath(area);

        QPainterPath line;
        line.moveTo(points[segment.first]);
        for (int i = segment.first + 1; i <= segment.second; ++i) {
            line.lineTo(points[i]);
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(kLine, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(line);
    }

    if (points.size() <= 40) {
        painter.setPen(QPen(kLine, 1.5));
        painter.setBrush(Qt::white);
        for (const auto& point : points) {
            painter.drawEllipse(point, 3.0, 3.0);
        }
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(kLine);
        for (const auto& segment : segments) {
            if (segment.second == segment.first) {
                painter.drawEllipse(points[segment.first], 3.2, 3.2);
            }
        }
    }

    // Last value marker and label.
    if (!points.isEmpty()) {
        const QPointF last = points.back();
        painter.setPen(QPen(kLine, 2.0));
        painter.setBrush(kLine);
        painter.drawEllipse(last, 4.0, 4.0);

        const QString lastLabel = QString::number(values_.back(), 'f',
                                                 maxValue >= 50.0 ? 0 : 1).replace('.', ',');
        QFont lastFont = painter.font();
        lastFont.setPointSize(8);
        lastFont.setBold(true);
        painter.setFont(lastFont);
        const double labelWidth = QFontMetrics(lastFont).horizontalAdvance(lastLabel) + 10.0;
        QRectF box(last.x() - labelWidth / 2.0, last.y() - 24.0, labelWidth, 17.0);
        if (box.right() > plot.right()) {
            box.moveRight(plot.right());
        }
        if (box.left() < plot.left()) {
            box.moveLeft(plot.left());
        }
        if (box.top() < 36.0) {
            box.moveTop(last.y() + 7.0);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(17, 24, 39, 220));
        painter.drawRoundedRect(box, 5.0, 5.0);
        painter.setPen(Qt::white);
        painter.drawText(box, Qt::AlignCenter, lastLabel);
    }
}

BarChartWidget::BarChartWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(190);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void BarChartWidget::setTitle(const QString& title) {
    title_ = title;
    update();
}

void BarChartWidget::setUnit(const QString& unit) {
    unit_ = unit;
    update();
}

void BarChartWidget::setPlaceholder(const QString& text) {
    placeholder_ = text;
    update();
}

void BarChartWidget::setBars(const QStringList& labels, const QVector<double>& values) {
    labels_ = labels;
    values_ = values;
    update();
}

void BarChartWidget::clear() {
    labels_.clear();
    values_.clear();
    update();
}

void BarChartWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect rect = this->rect();
    drawChartFrame(painter, rect, title_, unit_);

    if (values_.isEmpty() || labels_.size() != values_.size()) {
        drawEmptyState(painter, rect, placeholder_);
        return;
    }

    const QRectF plot(52.0, 52.0, rect.width() - 72.0, rect.height() - 84.0);
    if (plot.width() <= 10.0 || plot.height() <= 10.0) {
        return;
    }

    double maxValue = 0.0;
    double minValue = 0.0;
    for (const double value : values_) {
        if (std::isfinite(value)) {
            maxValue = std::max(maxValue, value);
            minValue = std::min(minValue, value);
        }
    }
    const bool allowNegative = minValue < 0.0;
    const double axisMax = niceCeil(std::max(0.0, maxValue) * 1.08);
    drawYAxis(painter, plot, axisMax);

    auto mapY = [&](double value) {
        return plot.bottom() - std::clamp(value / axisMax, allowNegative ? -1.0 : 0.0, 1.0) * plot.height();
    };

    QFont font = painter.font();
    font.setPointSize(8);
    font.setBold(false);
    painter.setFont(font);

    const int count = values_.size();
    const double slotWidth = plot.width() / static_cast<double>(count);
    const double barWidth = std::max(3.0, std::min(34.0, slotWidth * 0.66));
    const int labelEvery = count <= 12 ? 1 : (count <= 16 ? 2 : std::max(1, count / 12));

    for (int i = 0; i < count; ++i) {
        const double value = std::isfinite(values_[i]) ? values_[i] : 0.0;
        const double centerX = plot.left() + slotWidth * (static_cast<double>(i) + 0.5);
        const double baseline = mapY(0.0);
        const double valueY = mapY(value);
        const double top = std::min(baseline, valueY);
        const double height = std::abs(baseline - valueY);
        const QRectF bar(centerX - barWidth / 2.0, top, barWidth, std::max(1.0, height));
        const bool isMaximum = count > 1 && value > 0.0 && value >= maxValue - 1e-9;
        painter.setPen(Qt::NoPen);
        painter.setBrush(isMaximum ? kBarMax : kBar);
        painter.drawRoundedRect(bar, 3.0, 3.0);

        if (i % labelEvery == 0) {
            painter.setPen(kMuted);
            painter.drawText(QRectF(centerX - 22.0, plot.bottom() + 6.0, 44.0, 16.0),
                             Qt::AlignHCenter | Qt::AlignVCenter, labels_[i]);
        }
        if (count <= 12 && height > 16.0) {
            painter.setPen(QColor(71, 85, 105));
            const QString text = QString::number(value, 'f', value >= 50.0 ? 0 : 1).replace('.', ',');
            painter.drawText(QRectF(centerX - 30.0, top - 16.0, 60.0, 15.0),
                             Qt::AlignHCenter | Qt::AlignVCenter, text);
        }
    }
}

}  // namespace parking::ui
