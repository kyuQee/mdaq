#include "ScientificPlotItem.hpp"

#include <QFontMetricsF>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstdio>

ScientificPlotItem::ScientificPlotItem(QQuickItem* parent)
    : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setOpaquePainting(true);
    setAntialiasing(false);
}

void ScientificPlotItem::setYAxisLabel(const QString& label) {
    if (yAxisLabel_ == label) return;
    yAxisLabel_ = label;
    emit appearanceChanged();
    update();
}

void ScientificPlotItem::setUnitSuffix(const QString& suffix) {
    if (unitSuffix_ == suffix) return;
    unitSuffix_ = suffix;
    emit appearanceChanged();
    update();
}

void ScientificPlotItem::setLineColor(const QColor& color) {
    if (lineColor_ == color) return;
    lineColor_ = color;
    emit appearanceChanged();
    update();
}

void ScientificPlotItem::setAutoScale(bool enabled) {
    if (autoScale_ == enabled) return;
    autoScale_ = enabled;
    if (autoScale_) recomputeAutoBounds();
    emit autoScaleChanged();
    update();
}

void ScientificPlotItem::setChannelDown(bool isDown) {
    if (channelDown_ == isDown) return;
    channelDown_ = isDown;
    emit dataChanged();
    update();
}

void ScientificPlotItem::setIntegerValues(bool isInteger) {
    if (integerValues_ == isInteger) return;
    integerValues_ = isInteger;
    emit appearanceChanged();
    update();
}

void ScientificPlotItem::resetZoom() {
    autoScale_ = true;
    recomputeAutoBounds();
    emit autoScaleChanged();
    update();
}

void ScientificPlotItem::setSeriesData(const std::vector<double>& values, uint64_t totalSampleOffset) {
    samples_         = values;
    sampleBaseIndex_ = (totalSampleOffset >= values.size()) ? (totalSampleOffset - values.size()) : 0;

    if (!samples_.empty()) {
        double minVal = samples_[0];
        double maxVal = samples_[0];
        double sumVal = 0.0;
        for (double v : samples_) {
            if (v < minVal) minVal = v;
            if (v > maxVal) maxVal = v;
            sumVal += v;
        }
        statMin_  = minVal;
        statMax_  = maxVal;
        statMean_ = sumVal / static_cast<double>(samples_.size());
        statLast_ = samples_.back();
    }

    if (autoScale_) recomputeAutoBounds();
    emit dataChanged();
    update();
}

void ScientificPlotItem::recomputeAutoBounds() {
    if (samples_.empty()) {
        viewXMin_ = 0.0;
        viewXMax_ = 1.0;
        viewYMin_ = 0.0;
        viewYMax_ = 1.0;
        return;
    }

    viewXMin_ = 0.0;
    viewXMax_ = std::max(1.0, static_cast<double>(samples_.size() - 1));

    const double span = statMax_ - statMin_;
    if (span <= 1e-12) {
        const double pad = std::max(1.0, std::abs(statMin_) * 0.05);
        viewYMin_ = statMin_ - pad;
        viewYMax_ = statMax_ + pad;
    } else {
        const double pad = span * 0.07;
        viewYMin_ = statMin_ - pad;
        viewYMax_ = statMax_ + pad;
    }
}

QRectF ScientificPlotItem::computePlotRect() const {
    const qreal leftMargin   = 74.0;
    const qreal rightMargin  = 16.0;
    const qreal topMargin    = 24.0;
    const qreal bottomMargin = 28.0;
    const qreal w = std::max<qreal>(10.0, width() - leftMargin - rightMargin);
    const qreal h = std::max<qreal>(10.0, height() - topMargin - bottomMargin);
    return QRectF(leftMargin, topMargin, w, h);
}

double ScientificPlotItem::computeNiceStep(double rawRange, int targetTicks) {
    if (rawRange <= 0.0 || targetTicks <= 0) return 1.0;
    const double roughStep = rawRange / static_cast<double>(targetTicks);
    const double magnitude = std::pow(10.0, std::floor(std::log10(roughStep)));
    const double normalized = roughStep / magnitude;
    double niceNormalized = 1.0;
    if (normalized <= 1.5)      niceNormalized = 1.0;
    else if (normalized <= 3.0) niceNormalized = 2.0;
    else if (normalized <= 7.0) niceNormalized = 5.0;
    else                        niceNormalized = 10.0;
    return niceNormalized * magnitude;
}

QString ScientificPlotItem::formatCompactValue(double value, bool isInteger) {
    const double absVal = std::abs(value);
    if (absVal >= 1e9)  return QString::number(value / 1e9, 'f', 2) + QStringLiteral("G");
    if (absVal >= 1e6)  return QString::number(value / 1e6, 'f', 2) + QStringLiteral("M");
    if (absVal >= 1e4)  return QString::number(value / 1e3, 'f', 1) + QStringLiteral("k");
    if (isInteger)      return QString::number(static_cast<qlonglong>(std::llround(value)));
    if (absVal >= 100)  return QString::number(value, 'f', 1);
    return QString::number(value, 'f', 2);
}

void ScientificPlotItem::paint(QPainter* painter) {
    painter->fillRect(boundingRect(), QColor("#040404"));
    const QRectF plot = computePlotRect();

    QFont monoFont(QStringLiteral("JetBrains Mono"));
    monoFont.setStyleHint(QFont::Monospace);
    monoFont.setPixelSize(11);
    painter->setFont(monoFont);

    if (samples_.size() < 2) {
        painter->setPen(QColor("#303030"));
        painter->drawRect(plot);
        painter->setPen(channelDown_ ? QColor("#e5484d") : QColor("#888888"));
        const QString msg = channelDown_
            ? QStringLiteral("CHANNEL DOWN — DATA FROZEN")
            : QStringLiteral("Waiting for samples...");
        painter->drawText(plot, Qt::AlignCenter, msg);
        return;
    }

    const double xRange = std::max(1e-9, viewXMax_ - viewXMin_);
    const double yRange = std::max(1e-9, viewYMax_ - viewYMin_);

    // Base-offset mode for large 48-bit counters with tight dynamic range
    const bool useBaseOffset = (std::abs(viewYMin_) >= 1e5 && (yRange / std::abs(viewYMin_)) < 0.05);
    const double yBaseOffset = useBaseOffset ? std::floor(viewYMin_) : 0.0;

    // 1. Scientific Grid + Y Ticks
    const int yTargetTicks = std::clamp(static_cast<int>(plot.height() / 36.0), 3, 8);
    const double yStep = computeNiceStep(yRange, yTargetTicks);
    const double firstYTick = std::ceil(viewYMin_ / yStep) * yStep;

    QPen majorGridPen(QColor("#1d1d1d"), 1, Qt::SolidLine);
    QPen axisBorderPen(QColor("#3a3a3a"), 1, Qt::SolidLine);
    QPen tickTextPen(QColor("#9a9a9a"));

    for (double yTick = firstYTick; yTick <= viewYMax_ + (yStep * 0.001); yTick += yStep) {
        const qreal py = plot.bottom() - ((yTick - viewYMin_) / yRange) * plot.height();
        if (py < plot.top() - 1.0 || py > plot.bottom() + 1.0) continue;

        painter->setPen(majorGridPen);
        painter->drawLine(QPointF(plot.left(), py), QPointF(plot.right(), py));

        painter->setPen(tickTextPen);
        const double displayValue = useBaseOffset ? (yTick - yBaseOffset) : yTick;
        QString label = useBaseOffset
            ? (QStringLiteral("+") + formatCompactValue(displayValue, integerValues_))
            : formatCompactValue(displayValue, integerValues_);
        if (!useBaseOffset && !unitSuffix_.isEmpty()) label += unitSuffix_;

        painter->drawText(QRectF(2, py - 8, plot.left() - 8, 16), Qt::AlignRight | Qt::AlignVCenter, label);
    }

    // 2. X Grid + Ticks
    const int xTargetTicks = std::clamp(static_cast<int>(plot.width() / 110.0), 4, 10);
    const double xStep = std::max(1.0, computeNiceStep(xRange, xTargetTicks));
    const double firstXTick = std::ceil(viewXMin_ / xStep) * xStep;

    for (double xTick = firstXTick; xTick <= viewXMax_ + 0.001; xTick += xStep) {
        const qreal px = plot.left() + ((xTick - viewXMin_) / xRange) * plot.width();
        if (px < plot.left() - 1.0 || px > plot.right() + 1.0) continue;

        painter->setPen(majorGridPen);
        painter->drawLine(QPointF(px, plot.top()), QPointF(px, plot.bottom()));

        painter->setPen(tickTextPen);
        const uint64_t realSampleIdx = sampleBaseIndex_ + static_cast<uint64_t>(std::max(0LL, std::llround(xTick)));
        painter->drawText(QRectF(px - 42, plot.bottom() + 4, 84, 18), Qt::AlignCenter,
                          formatCompactValue(static_cast<double>(realSampleIdx), true));
    }

    // 3. Plot trace using Min-Max pixel-column decimation (handles 8192+ points in <0.4ms)
    painter->save();
    painter->setClipRect(plot);

    const int plotPixelWidth = std::max(1, static_cast<int>(std::ceil(plot.width())));
    const size_t firstIdx = static_cast<size_t>(std::clamp(std::floor(viewXMin_), 0.0, static_cast<double>(samples_.size() - 1)));
    const size_t lastIdx  = static_cast<size_t>(std::clamp(std::ceil(viewXMax_),  0.0, static_cast<double>(samples_.size() - 1)));
    const size_t visibleCount = (lastIdx >= firstIdx) ? (lastIdx - firstIdx + 1) : 0;

    QColor activeColor = channelDown_ ? QColor("#e5484d") : lineColor_;
    QPen tracePen(activeColor, 1.5);
    tracePen.setCosmetic(true);
    painter->setPen(tracePen);

    auto mapX = [&](double xVal) -> qreal {
        return plot.left() + ((xVal - viewXMin_) / xRange) * plot.width();
    };
    auto mapY = [&](double yVal) -> qreal {
        return plot.bottom() - ((yVal - viewYMin_) / yRange) * plot.height();
    };

    if (visibleCount <= static_cast<size_t>(plotPixelWidth * 2)) {
        // Direct polyline when <= 2 samples per pixel
        painter->setRenderHint(QPainter::Antialiasing, true);
        std::vector<QPointF> poly;
        poly.reserve(visibleCount);
        for (size_t idx = firstIdx; idx <= lastIdx; ++idx) {
            poly.emplace_back(mapX(static_cast<double>(idx)), mapY(samples_[idx]));
        }
        if (poly.size() >= 2) {
            painter->drawPolyline(poly.data(), static_cast<int>(poly.size()));
        }
    } else {
        // Min-Max vertical envelope per pixel column (lossless spike preservation)
        std::vector<QPointF> envelope;
        envelope.reserve(static_cast<size_t>(plotPixelWidth * 4));
        const double samplesPerPixel = xRange / static_cast<double>(plotPixelWidth);

        for (int col = 0; col < plotPixelWidth; ++col) {
            const double colStartX = viewXMin_ + static_cast<double>(col) * samplesPerPixel;
            const double colEndX   = colStartX + samplesPerPixel;
            const size_t s0 = static_cast<size_t>(std::clamp(std::floor(colStartX), 0.0, static_cast<double>(samples_.size() - 1)));
            const size_t s1 = static_cast<size_t>(std::clamp(std::ceil(colEndX),   0.0, static_cast<double>(samples_.size() - 1)));
            if (s0 > s1) continue;

            double colMin = samples_[s0];
            double colMax = samples_[s0];
            for (size_t idx = s0 + 1; idx <= s1; ++idx) {
                const double v = samples_[idx];
                if (v < colMin) colMin = v;
                if (v > colMax) colMax = v;
            }
            const qreal px = plot.left() + static_cast<qreal>(col) + 0.5;
            envelope.emplace_back(px, mapY(samples_[s0]));
            envelope.emplace_back(px, mapY(colMin));
            envelope.emplace_back(px, mapY(colMax));
            envelope.emplace_back(px, mapY(samples_[s1]));
        }
        if (envelope.size() >= 2) {
            painter->drawPolyline(envelope.data(), static_cast<int>(envelope.size()));
        }
    }
    painter->restore();

    // 4. Plot Frame
    painter->setPen(axisBorderPen);
    painter->drawRect(plot);

    // 5. Top HUD: Base offset + scientific stats
    QString hudLeft;
    if (useBaseOffset) {
        hudLeft = QString("Base: %1   ").arg(static_cast<qlonglong>(std::llround(yBaseOffset)));
    }
    hudLeft += QString("N=%1   Min=%2   Max=%3   Mean=%4   Last=%5")
        .arg(samples_.size())
        .arg(formatCompactValue(statMin_, integerValues_))
        .arg(formatCompactValue(statMax_, integerValues_))
        .arg(formatCompactValue(statMean_, false))
        .arg(formatCompactValue(statLast_, integerValues_));
    if (!unitSuffix_.isEmpty()) hudLeft += unitSuffix_;

    painter->setPen(QColor("#b0b0b0"));
    painter->drawText(QRectF(plot.left(), 3, plot.width() - 180, 18), Qt::AlignLeft | Qt::AlignVCenter, hudLeft);

    if (channelDown_) {
        painter->setPen(QColor("#e5484d"));
        painter->drawText(QRectF(plot.right() - 185, 3, 185, 18), Qt::AlignRight | Qt::AlignVCenter,
                          QStringLiteral("DOWN (FROZEN)"));
    } else if (!autoScale_) {
        painter->setPen(QColor("#d99b26"));
        painter->drawText(QRectF(plot.right() - 185, 3, 185, 18), Qt::AlignRight | Qt::AlignVCenter,
                          QStringLiteral("MANUAL ZOOM (dbl-click reset)"));
    }

    // 6. Hover Crosshair + Snapped Readout
    if (hoverActive_ && plot.contains(hoverPos_)) {
        const double xData = viewXMin_ + ((hoverPos_.x() - plot.left()) / plot.width()) * xRange;
        const size_t snappedIdx = static_cast<size_t>(std::clamp(std::llround(xData), 0LL, static_cast<long long>(samples_.size() - 1)));
        const double snappedVal = samples_[snappedIdx];
        const qreal  sx = mapX(static_cast<double>(snappedIdx));
        const qreal  sy = mapY(snappedVal);

        QPen crossPen(QColor("#555555"), 1, Qt::DashLine);
        painter->setPen(crossPen);
        painter->drawLine(QPointF(sx, plot.top()), QPointF(sx, plot.bottom()));
        painter->drawLine(QPointF(plot.left(), sy), QPointF(plot.right(), sy));

        painter->setPen(Qt::NoPen);
        painter->setBrush(activeColor);
        painter->drawEllipse(QPointF(sx, sy), 3.5, 3.5);

        const uint64_t realIdx = sampleBaseIndex_ + snappedIdx;
        QString valStr = integerValues_
            ? QString::number(static_cast<qlonglong>(std::llround(snappedVal)))
            : QString::number(snappedVal, 'f', 3);
        const QString readout = QString("Sample #%1  |  %2%3").arg(realIdx).arg(valStr, unitSuffix_);

        const QFontMetricsF fm(monoFont);
        const qreal boxW = fm.horizontalAdvance(readout) + 14.0;
        const qreal boxH = 22.0;
        qreal boxX = sx + 10.0;
        if (boxX + boxW > plot.right()) boxX = sx - boxW - 10.0;
        qreal boxY = sy - boxH - 8.0;
        if (boxY < plot.top()) boxY = sy + 10.0;

        painter->setPen(QColor("#444444"));
        painter->setBrush(QColor(12, 12, 12, 230));
        painter->drawRect(QRectF(boxX, boxY, boxW, boxH));
        painter->setPen(QColor("#f0f0f0"));
        painter->drawText(QRectF(boxX + 7, boxY, boxW - 14, boxH), Qt::AlignVCenter | Qt::AlignLeft, readout);
    }
}

void ScientificPlotItem::hoverMoveEvent(QHoverEvent* event) {
    hoverActive_ = true;
    hoverPos_    = event->position();
    update();
}

void ScientificPlotItem::hoverLeaveEvent(QHoverEvent*) {
    hoverActive_ = false;
    update();
}

void ScientificPlotItem::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && computePlotRect().contains(event->position())) {
        dragging_      = true;
        dragStartPos_  = event->position();
        dragStartXMin_ = viewXMin_;
        dragStartXMax_ = viewXMax_;
        dragStartYMin_ = viewYMin_;
        dragStartYMax_ = viewYMax_;
        event->accept();
    }
}

void ScientificPlotItem::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) return;
    const QRectF plot = computePlotRect();
    const qreal dx = event->position().x() - dragStartPos_.x();
    const qreal dy = event->position().y() - dragStartPos_.y();

    const double xRange = dragStartXMax_ - dragStartXMin_;
    const double yRange = dragStartYMax_ - dragStartYMin_;
    viewXMin_ = dragStartXMin_ - (dx / plot.width()) * xRange;
    viewXMax_ = dragStartXMax_ - (dx / plot.width()) * xRange;
    viewYMin_ = dragStartYMin_ + (dy / plot.height()) * yRange;
    viewYMax_ = dragStartYMax_ + (dy / plot.height()) * yRange;

    if (autoScale_) {
        autoScale_ = false;
        emit autoScaleChanged();
    }
    update();
}

void ScientificPlotItem::mouseReleaseEvent(QMouseEvent*) {
    dragging_ = false;
}

void ScientificPlotItem::mouseDoubleClickEvent(QMouseEvent*) {
    resetZoom();
}

void ScientificPlotItem::wheelEvent(QWheelEvent* event) {
    const QRectF plot = computePlotRect();
    const QPointF pos = event->position();
    if (!plot.contains(pos) || samples_.size() < 2) return;

    const double zoomFactor = (event->angleDelta().y() > 0) ? 0.8 : 1.25;
    const double relX = (pos.x() - plot.left()) / plot.width();
    const double relY = (plot.bottom() - pos.y()) / plot.height();

    const double anchorX = viewXMin_ + relX * (viewXMax_ - viewXMin_);
    const double anchorY = viewYMin_ + relY * (viewYMax_ - viewYMin_);

    const double newXRange = std::max(2.0, (viewXMax_ - viewXMin_) * zoomFactor);
    const double newYRange = std::max(1e-6, (viewYMax_ - viewYMin_) * zoomFactor);

    viewXMin_ = anchorX - relX * newXRange;
    viewXMax_ = anchorX + (1.0 - relX) * newXRange;
    if (event->modifiers() & Qt::ShiftModifier) {
        viewYMin_ = anchorY - relY * newYRange;
        viewYMax_ = anchorY + (1.0 - relY) * newYRange;
    }

    if (autoScale_) {
        autoScale_ = false;
        emit autoScaleChanged();
    }
    update();
    event->accept();
}
