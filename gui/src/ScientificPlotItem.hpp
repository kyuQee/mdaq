#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QString>
#include <vector>

class ScientificPlotItem : public QQuickPaintedItem {
    Q_OBJECT

    Q_PROPERTY(QString yAxisLabel READ yAxisLabel WRITE setYAxisLabel NOTIFY appearanceChanged)
    Q_PROPERTY(QString unitSuffix READ unitSuffix WRITE setUnitSuffix NOTIFY appearanceChanged)
    Q_PROPERTY(QColor lineColor READ lineColor WRITE setLineColor NOTIFY appearanceChanged)
    Q_PROPERTY(bool autoScale READ autoScale WRITE setAutoScale NOTIFY autoScaleChanged)
    Q_PROPERTY(bool channelDown READ channelDown WRITE setChannelDown NOTIFY dataChanged)
    Q_PROPERTY(bool integerValues READ integerValues WRITE setIntegerValues NOTIFY appearanceChanged)
    Q_PROPERTY(int pointCount READ pointCount NOTIFY dataChanged)

public:
    explicit ScientificPlotItem(QQuickItem* parent = nullptr);

    QString yAxisLabel() const { return yAxisLabel_; }
    QString unitSuffix() const { return unitSuffix_; }
    QColor  lineColor() const { return lineColor_; }
    bool    autoScale() const { return autoScale_; }
    bool    channelDown() const { return channelDown_; }
    bool    integerValues() const { return integerValues_; }
    int     pointCount() const { return static_cast<int>(samples_.size()); }

    void setYAxisLabel(const QString& label);
    void setUnitSuffix(const QString& suffix);
    void setLineColor(const QColor& color);
    void setAutoScale(bool enabled);
    void setChannelDown(bool isDown);
    void setIntegerValues(bool isInteger);

    void setSeriesData(const std::vector<double>& values, uint64_t totalSampleOffset);

    Q_INVOKABLE void resetZoom();

    void paint(QPainter* painter) override;

signals:
    void appearanceChanged();
    void autoScaleChanged();
    void dataChanged();

protected:
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QRectF computePlotRect() const;
    void   recomputeAutoBounds();
    static double  computeNiceStep(double rawRange, int targetTicks);
    static QString formatCompactValue(double value, bool isInteger);

    QString yAxisLabel_;
    QString unitSuffix_;
    QColor  lineColor_{"#f0f0f0"};
    bool    autoScale_     = true;
    bool    channelDown_   = false;
    bool    integerValues_ = false;

    std::vector<double> samples_;
    uint64_t            sampleBaseIndex_ = 0;

    double viewXMin_ = 0.0;
    double viewXMax_ = 1.0;
    double viewYMin_ = 0.0;
    double viewYMax_ = 1.0;

    double statMin_  = 0.0;
    double statMax_  = 0.0;
    double statMean_ = 0.0;
    double statLast_ = 0.0;

    bool    hoverActive_ = false;
    QPointF hoverPos_;
    bool    dragging_    = false;
    QPointF dragStartPos_;
    double  dragStartXMin_ = 0.0;
    double  dragStartXMax_ = 1.0;
    double  dragStartYMin_ = 0.0;
    double  dragStartYMax_ = 1.0;
};
