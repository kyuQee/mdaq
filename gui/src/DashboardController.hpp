#pragma once

#include "DaqListModel.hpp"
#include "PacketFeedModel.hpp"
#include "ScientificPlotItem.hpp"
#include "mdaq/DaqEngine.hpp"

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <cstdint>
#include <string>

class DashboardController : public QObject {
    Q_OBJECT

    Q_PROPERTY(DaqListModel* daqModel READ daqModel CONSTANT)
    Q_PROPERTY(PacketFeedModel* packetFeedModel READ packetFeedModel CONSTANT)
    Q_PROPERTY(int udpListenPort READ udpListenPort NOTIFY configChanged)
    Q_PROPERTY(QString transportLabel READ transportLabel NOTIFY configChanged)
    Q_PROPERTY(bool kernelBypassActive READ kernelBypassActive NOTIFY configChanged)
    Q_PROPERTY(bool engineRunning READ engineRunning NOTIFY configChanged)
    Q_PROPERTY(QString startupError READ startupError NOTIFY configChanged)
    Q_PROPERTY(QString configFilePath READ configFilePath NOTIFY configChanged)

    Q_PROPERTY(QString captureMode READ captureMode NOTIFY configChanged)
    Q_PROPERTY(QString captureInterface READ captureInterface NOTIFY configChanged)
    Q_PROPERTY(QString udpBindAddress READ udpBindAddress NOTIFY configChanged)
    Q_PROPERTY(int daqCommandPort READ daqCommandPort NOTIFY configChanged)
    Q_PROPERTY(int controlPort READ controlPort NOTIFY configChanged)
    Q_PROPERTY(bool enableControlServer READ enableControlServer NOTIFY configChanged)
    Q_PROPERTY(bool udpReuseAddress READ udpReuseAddress NOTIFY configChanged)
    Q_PROPERTY(int udpRecvBufferKb READ udpRecvBufferKb NOTIFY configChanged)
    Q_PROPERTY(int socketTimeoutMs READ socketTimeoutMs NOTIFY configChanged)
    Q_PROPERTY(int daqTimeoutSeconds READ daqTimeoutSeconds NOTIFY configChanged)
    Q_PROPERTY(bool autoProbeEnabled READ autoProbeEnabled NOTIFY configChanged)
    Q_PROPERTY(int autoProbeIntervalSec READ autoProbeIntervalSec NOTIFY configChanged)
    Q_PROPERTY(int defaultChannelCount READ defaultChannelCount NOTIFY configChanged)
    Q_PROPERTY(bool persistRegistry READ persistRegistry NOTIFY configChanged)
    Q_PROPERTY(int uiRefreshMs READ uiRefreshMs NOTIFY configChanged)
    Q_PROPERTY(int graphRefreshMs READ graphRefreshMs NOTIFY configChanged)

    Q_PROPERTY(int activeTab READ activeTab WRITE setActiveTab NOTIFY activeTabChanged)
    Q_PROPERTY(int graphWindowSamples READ graphWindowSamples WRITE setGraphWindowSamples NOTIFY graphWindowChanged)

    Q_PROPERTY(int activeDaqCount READ activeDaqCount NOTIFY telemetryUpdated)
    Q_PROPERTY(int maxRegistrySlots READ maxRegistrySlots NOTIFY telemetryUpdated)
    Q_PROPERTY(qulonglong totalPackets READ totalPackets NOTIFY telemetryUpdated)
    Q_PROPERTY(qulonglong totalGrains READ totalGrains NOTIFY telemetryUpdated)
    Q_PROPERTY(double aggregateGrainsPerSec READ aggregateGrainsPerSec NOTIFY telemetryUpdated)
    Q_PROPERTY(qulonglong totalSequenceErrors READ totalSequenceErrors NOTIFY telemetryUpdated)
    Q_PROPERTY(qulonglong totalChecksumErrors READ totalChecksumErrors NOTIFY telemetryUpdated)
    Q_PROPERTY(int healthyChannelCount READ healthyChannelCount NOTIFY telemetryUpdated)
    Q_PROPERTY(int unknownChannelCount READ unknownChannelCount NOTIFY telemetryUpdated)
    Q_PROPERTY(int downChannelCount READ downChannelCount NOTIFY telemetryUpdated)

    Q_PROPERTY(int selectedSlotId READ selectedSlotId NOTIFY selectionUpdated)
    Q_PROPERTY(int selectedChannelNumber READ selectedChannelNumber NOTIFY selectionUpdated)
    Q_PROPERTY(QString selectedDaqAlias READ selectedDaqAlias NOTIFY selectionUpdated)
    Q_PROPERTY(QString selectedDaqIp READ selectedDaqIp NOTIFY selectionUpdated)
    Q_PROPERTY(QString selectedDaqMac READ selectedDaqMac NOTIFY selectionUpdated)
    Q_PROPERTY(QString selectedChannelStatusText READ selectedChannelStatusText NOTIFY telemetryUpdated)
    Q_PROPERTY(QString selectedChannelHealthColor READ selectedChannelHealthColor NOTIFY telemetryUpdated)
    Q_PROPERTY(bool selectedChannelIsDown READ selectedChannelIsDown NOTIFY telemetryUpdated)
    Q_PROPERTY(qulonglong selectedChannelLatestCounter READ selectedChannelLatestCounter NOTIFY telemetryUpdated)
    Q_PROPERTY(qulonglong selectedChannelSampleCount READ selectedChannelSampleCount NOTIFY telemetryUpdated)
    Q_PROPERTY(double selectedChannelEfficiency READ selectedChannelEfficiency NOTIFY telemetryUpdated)
    Q_PROPERTY(int selectedChannelMetricValue READ selectedChannelMetricValue NOTIFY telemetryUpdated)
    Q_PROPERTY(QString selectedChannelLastDeltaText READ selectedChannelLastDeltaText NOTIFY telemetryUpdated)
    Q_PROPERTY(QString selectedChannelMeanDeltaText READ selectedChannelMeanDeltaText NOTIFY telemetryUpdated)

    Q_PROPERTY(bool capturePaused READ capturePaused WRITE setCapturePaused NOTIFY captureStateChanged)
    Q_PROPERTY(qulonglong totalCapturedPackets READ totalCapturedPackets NOTIFY telemetryUpdated)

    Q_PROPERTY(QStringList commandLog READ commandLog NOTIFY commandLogUpdated)

public:
    explicit DashboardController(
        const mdaq::RuntimeConfig& config,
        std::string                configPath = "",
        QObject*                   parent = nullptr
    );
    ~DashboardController() override;

    DaqListModel*    daqModel() { return &daqModel_; }
    PacketFeedModel* packetFeedModel() { return &packetFeedModel_; }
    int              udpListenPort() const { return engine_.config().udpListenPort; }
    QString          transportLabel() const { return QString::fromStdString(engine_.activeTransportLabel()); }
    bool             kernelBypassActive() const { return engine_.isUsingKernelBypass(); }
    bool             engineRunning() const { return engine_.isRunning(); }
    QString          startupError() const { return startupError_; }
    QString          configFilePath() const { return QString::fromStdString(configPath_); }

    QString          captureMode() const {
        return engine_.config().captureMode == mdaq::CaptureMode::KernelBypass
            ? QStringLiteral("kernel_bypass") : QStringLiteral("udp_socket");
    }
    QString          captureInterface() const { return QString::fromStdString(engine_.config().captureInterface); }
    QString          udpBindAddress() const { return QString::fromStdString(engine_.config().udpBindAddress); }
    int              daqCommandPort() const { return engine_.config().daqCommandPort; }
    int              controlPort() const { return engine_.config().controlPort; }
    bool             enableControlServer() const { return engine_.config().enableControlServer; }
    bool             udpReuseAddress() const { return engine_.config().udpReuseAddress; }
    int              udpRecvBufferKb() const { return static_cast<int>(engine_.config().udpRecvBufferKb); }
    int              socketTimeoutMs() const { return static_cast<int>(engine_.config().socketTimeoutMs); }
    int              daqTimeoutSeconds() const { return static_cast<int>(engine_.config().daqTimeoutSeconds); }
    bool             autoProbeEnabled() const { return engine_.config().autoProbeEnabled; }
    int              autoProbeIntervalSec() const { return static_cast<int>(engine_.config().autoProbeIntervalSec); }
    int              defaultChannelCount() const { return static_cast<int>(engine_.config().defaultChannelCount); }
    bool             persistRegistry() const { return engine_.config().persistRegistry; }
    int              uiRefreshMs() const { return static_cast<int>(engine_.config().uiRefreshMs); }
    int              graphRefreshMs() const { return static_cast<int>(engine_.config().graphRefreshMs); }

    int              activeTab() const { return activeTab_; }
    int              graphWindowSamples() const { return graphWindowSamples_; }
    void             setActiveTab(int tabIndex);
    void             setGraphWindowSamples(int maxSamples);

    int        activeDaqCount() const { return static_cast<int>(cachedStats_.activeDaqCount); }
    int        maxRegistrySlots() const { return static_cast<int>(cachedStats_.maxRegistrySlots); }
    qulonglong totalPackets() const { return cachedStats_.totalPackets; }
    qulonglong totalGrains() const { return cachedStats_.totalGrains; }
    double     aggregateGrainsPerSec() const { return cachedStats_.aggregateGrainsPerSec; }
    qulonglong totalSequenceErrors() const { return cachedStats_.totalSequenceErrors; }
    qulonglong totalChecksumErrors() const { return cachedStats_.totalChecksumErrors; }
    int        healthyChannelCount() const { return static_cast<int>(cachedStats_.healthyChannelCount); }
    int        unknownChannelCount() const { return static_cast<int>(cachedStats_.unknownChannelCount); }
    int        downChannelCount() const { return static_cast<int>(cachedStats_.downChannelCount); }

    int        selectedSlotId() const { return selectedSlotId_; }
    int        selectedChannelNumber() const { return selectedChannelNumber_; }
    QString    selectedDaqAlias() const;
    QString    selectedDaqIp() const;
    QString    selectedDaqMac() const;
    QString    selectedChannelStatusText() const;
    QString    selectedChannelHealthColor() const;
    bool       selectedChannelIsDown() const;
    qulonglong selectedChannelLatestCounter() const;
    qulonglong selectedChannelSampleCount() const;
    double     selectedChannelEfficiency() const;
    int        selectedChannelMetricValue() const;
    QString    selectedChannelLastDeltaText() const { return lastDeltaText_; }
    QString    selectedChannelMeanDeltaText() const { return meanDeltaText_; }

    bool       capturePaused() const { return capturePaused_; }
    qulonglong totalCapturedPackets() const { return engine_.captureRing().totalCapturedCount(); }
    void       setCapturePaused(bool paused);

    QStringList commandLog() const { return commandLog_; }

    Q_INVOKABLE bool applyConfig(const QVariantMap& values);
    Q_INVOKABLE void bindPlots(
        ScientificPlotItem* counterPlot,
        ScientificPlotItem* efficiencyPlot,
        ScientificPlotItem* metricPlot
    );
    Q_INVOKABLE void resetAllPlotZooms();
    Q_INVOKABLE void selectChannel(int slotId, int channelNumber);
    Q_INVOKABLE void stepSelectedChannel(int delta);
    Q_INVOKABLE void sendChannelCheck(int slotId, int channelNumber);
    Q_INVOKABLE void sendFullStatusCheck(int slotId);
    Q_INVOKABLE void sendFlush(int slotId);
    Q_INVOKABLE void checkAllDaqs();
    Q_INVOKABLE void flushAllDaqs();
    Q_INVOKABLE void clearRegistry();
    Q_INVOKABLE void clearCommandLog();
    Q_INVOKABLE void clearPacketCapture();

signals:
    void telemetryUpdated();
    void selectionUpdated();
    void commandLogUpdated();
    void captureStateChanged();
    void activeTabChanged();
    void graphWindowChanged();
    void configChanged();

private slots:
    void refreshFromEngine();

private:
    void appendLogLine(const QString& message);
    void pushDataToPlots();
    void updateCaptureRingState();
    void updateTimerInterval();

    mdaq::DaqEngine               engine_;
    std::string                   configPath_;
    QString                       startupError_;
    DaqListModel                  daqModel_;
    PacketFeedModel               packetFeedModel_;
    QTimer                        refreshTimer_;
    mdaq::AggregateStats          cachedStats_;
    mdaq::SelectedChannelSnapshot selectedSnapshot_;

    QPointer<ScientificPlotItem> counterPlot_;
    QPointer<ScientificPlotItem> efficiencyPlot_;
    QPointer<ScientificPlotItem> metricPlot_;

    int      activeTab_             = 0;
    int      graphWindowSamples_    = 8192;
    int      selectedSlotId_        = -1;
    int      selectedChannelNumber_ = -1;
    uint64_t lastRegistryRevision_  = UINT64_MAX;
    uint64_t lastCapturedCount_     = UINT64_MAX;

    QString  lastDeltaText_ = QStringLiteral("—");
    QString  meanDeltaText_ = QStringLiteral("—");

    bool        capturePaused_ = false;
    QStringList commandLog_;
};
