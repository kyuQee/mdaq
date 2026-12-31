#include "DashboardController.hpp"

#include <QDateTime>
#include <QQmlEngine>

DashboardController::DashboardController(const mdaq::RuntimeConfig& config, QObject* parent)
    : QObject(parent), engine_(config), packetFeedModel_(&engine_.captureRing()) {
    static bool qmlTypeRegistered = false;
    if (!qmlTypeRegistered) {
        qmlRegisterType<ScientificPlotItem>("mdaq", 1, 0, "ScientificPlot");
        qmlTypeRegistered = true;
    }

    if (engine_.start(true)) {
        appendLogLine(QString("Listening via %1 (cmd :%2, control :%3)")
            .arg(QString::fromStdString(engine_.activeTransportLabel()))
            .arg(config.daqCommandPort)
            .arg(config.controlPort));
        if (!engine_.startupWarningMessage().empty()) {
            appendLogLine(QString("WARNING: %1").arg(QString::fromStdString(engine_.startupWarningMessage())));
        }
    } else {
        appendLogLine(QString("ERROR: Failed to start transport (%1)")
            .arg(QString::fromStdString(engine_.activeTransportLabel())));
    }

    connect(&refreshTimer_, &QTimer::timeout, this, &DashboardController::refreshFromEngine);
    refreshTimer_.start(250);
    refreshFromEngine();
}

DashboardController::~DashboardController() {
    refreshTimer_.stop();
    engine_.stop();
}

void DashboardController::updateCaptureRingState() {
    // Only copy raw packets into the capture ring when viewing Raw Feed and not paused
    engine_.captureRing().setEnabled(activeTab_ == 3 && !capturePaused_);
}

void DashboardController::setActiveTab(int tabIndex) {
    if (activeTab_ == tabIndex) return;
    activeTab_            = tabIndex;
    lastRegistryRevision_ = UINT64_MAX;
    updateCaptureRingState();
    refreshTimer_.setInterval(activeTab_ == 1 ? 66 : 250);
    emit activeTabChanged();
    refreshFromEngine();
}

void DashboardController::setGraphWindowSamples(int maxSamples) {
    if (graphWindowSamples_ == maxSamples) return;
    graphWindowSamples_   = maxSamples;
    lastRegistryRevision_ = UINT64_MAX;
    emit graphWindowChanged();
    refreshFromEngine();
}

void DashboardController::setCapturePaused(bool paused) {
    if (capturePaused_ == paused) return;
    capturePaused_ = paused;
    updateCaptureRingState();
    emit captureStateChanged();
    if (!paused && activeTab_ == 3) {
        packetFeedModel_.syncFromRing();
    }
}

void DashboardController::clearPacketCapture() {
    engine_.captureRing().clear();
    packetFeedModel_.clearView();
    lastCapturedCount_ = 0;
    emit telemetryUpdated();
}

void DashboardController::bindPlots(
    ScientificPlotItem* counterPlot,
    ScientificPlotItem* efficiencyPlot,
    ScientificPlotItem* metricPlot
) {
    counterPlot_    = counterPlot;
    efficiencyPlot_ = efficiencyPlot;
    metricPlot_     = metricPlot;
    pushDataToPlots();
}

void DashboardController::resetAllPlotZooms() {
    if (counterPlot_)    counterPlot_->resetZoom();
    if (efficiencyPlot_) efficiencyPlot_->resetZoom();
    if (metricPlot_)     metricPlot_->resetZoom();
}

void DashboardController::pushDataToPlots() {
    const bool isDown = selectedChannelIsDown();

    lastDeltaText_ = QStringLiteral("—");
    meanDeltaText_ = QStringLiteral("—");
    const auto& counterVals = selectedSnapshot_.counterValues;
    if (counterVals.size() >= 2) {
        const double lastDelta = counterVals.back() - counterVals[counterVals.size() - 2];
        const double meanDelta = (counterVals.back() - counterVals.front()) / static_cast<double>(counterVals.size() - 1);
        lastDeltaText_ = QString("+%1").arg(static_cast<qlonglong>(lastDelta));
        meanDeltaText_ = QString::number(meanDelta, 'f', 1);
    }

    if (counterPlot_) {
        counterPlot_->setChannelDown(isDown);
        counterPlot_->setSeriesData(counterVals, selectedSnapshot_.channelSummary.totalSamplesReceived);
    }
    if (efficiencyPlot_) {
        efficiencyPlot_->setChannelDown(isDown);
        efficiencyPlot_->setSeriesData(selectedSnapshot_.efficiencyValues, selectedSnapshot_.channelSummary.totalMetricSamples);
    }
    if (metricPlot_) {
        metricPlot_->setChannelDown(isDown);
        metricPlot_->setSeriesData(selectedSnapshot_.metricValues, selectedSnapshot_.channelSummary.totalMetricSamples);
    }
}

void DashboardController::refreshFromEngine() {
    const uint64_t currentRevision = engine_.registry().revision();
    const uint64_t capturedCount   = engine_.captureRing().totalCapturedCount();

    const bool registryDirty = (currentRevision != lastRegistryRevision_);
    const bool feedDirty     = (activeTab_ == 3 && !capturePaused_ && capturedCount != lastCapturedCount_);
    if (!registryDirty && !feedDirty) return;

    lastRegistryRevision_ = currentRevision;
    lastCapturedCount_    = capturedCount;

    if (activeTab_ == 0) {
        const auto snapshot = engine_.registry().snapshotAllSummaries(&cachedStats_);
        daqModel_.applySnapshot(snapshot, true);
    } else if (activeTab_ == 1) {
        const bool selectionChanged = engine_.registry().snapshotSelectedChannel(
            selectedSlotId_, selectedChannelNumber_,
            static_cast<size_t>(graphWindowSamples_),
            selectedSnapshot_, &cachedStats_
        );
        pushDataToPlots();
        if (selectionChanged) emit selectionUpdated();
    } else if (activeTab_ == 2) {
        cachedStats_ = engine_.registry().computeAggregateStats();
    } else if (activeTab_ == 3) {
        cachedStats_ = engine_.registry().computeAggregateStats();
        if (!capturePaused_) packetFeedModel_.syncFromRing();
    } else if (activeTab_ == 4) {
        const auto snapshot = engine_.registry().snapshotAllSummaries(&cachedStats_);
        daqModel_.applySnapshot(snapshot, false);
    }

    emit telemetryUpdated();
}

void DashboardController::selectChannel(int slotId, int channelNumber) {
    selectedSlotId_        = slotId;
    selectedChannelNumber_ = channelNumber;
    engine_.registry().snapshotSelectedChannel(
        selectedSlotId_, selectedChannelNumber_,
        static_cast<size_t>(graphWindowSamples_),
        selectedSnapshot_, &cachedStats_
    );
    resetAllPlotZooms();
    pushDataToPlots();
    emit selectionUpdated();
    emit telemetryUpdated();
}

void DashboardController::stepSelectedChannel(int delta) {
    const auto& channels = selectedSnapshot_.availableChannels;
    if (channels.empty()) return;
    int currentIndex = 0;
    for (size_t index = 0; index < channels.size(); ++index) {
        if (channels[index] == selectedChannelNumber_) {
            currentIndex = static_cast<int>(index);
            break;
        }
    }
    const int channelCount = static_cast<int>(channels.size());
    const int nextIndex    = (currentIndex + delta + channelCount) % channelCount;
    selectChannel(selectedSlotId_, channels[static_cast<size_t>(nextIndex)]);
}

void DashboardController::sendChannelCheck(int slotId, int channelNumber) {
    std::string summary;
    engine_.sendChannelCheckRequest(static_cast<uint32_t>(slotId), static_cast<uint8_t>(channelNumber), summary);
    appendLogLine(QString::fromStdString(summary));
}

void DashboardController::sendFullStatusCheck(int slotId) {
    std::string summary;
    engine_.sendFullStatusCheck(static_cast<uint32_t>(slotId), summary);
    appendLogLine(QString::fromStdString(summary));
}

void DashboardController::sendFlush(int slotId) {
    std::string summary;
    engine_.sendFlushRequest(static_cast<uint32_t>(slotId), summary);
    appendLogLine(QString::fromStdString(summary));
}

void DashboardController::checkAllDaqs() {
    const auto daqs = engine_.registry().snapshotAllSummaries();
    if (daqs.empty()) {
        appendLogLine("No active DAQs to check.");
        return;
    }
    for (const auto& daq : daqs) {
        std::string summary;
        engine_.sendFullStatusCheck(daq.slotId, summary);
        appendLogLine(QString::fromStdString(summary));
    }
}

void DashboardController::flushAllDaqs() {
    const auto daqs = engine_.registry().snapshotAllSummaries();
    if (daqs.empty()) {
        appendLogLine("No active DAQs to flush.");
        return;
    }
    for (const auto& daq : daqs) {
        std::string summary;
        engine_.sendFlushRequest(daq.slotId, summary);
        appendLogLine(QString::fromStdString(summary));
    }
}

void DashboardController::clearRegistry() {
    engine_.registry().clearAll();
    selectedSlotId_        = -1;
    selectedChannelNumber_ = -1;
    selectedSnapshot_      = {};
    lastRegistryRevision_  = UINT64_MAX;
    refreshFromEngine();
    emit selectionUpdated();
    appendLogLine("Cleared DAQ registry.");
}

void DashboardController::clearCommandLog() {
    commandLog_.clear();
    emit commandLogUpdated();
}

void DashboardController::appendLogLine(const QString& message) {
    const QString timestamp = QDateTime::currentDateTime().toString("HH:mm:ss");
    commandLog_.prepend(QString("[%1] %2").arg(timestamp, message));
    if (commandLog_.size() > 60) commandLog_.removeLast();
    emit commandLogUpdated();
}

QString DashboardController::selectedDaqAlias() const {
    return selectedSnapshot_.hasDaq ? QString::fromStdString(selectedSnapshot_.daqSummary.alias()) : "No DAQ Selected";
}

QString DashboardController::selectedDaqIp() const {
    return selectedSnapshot_.hasDaq ? QString::fromStdString(selectedSnapshot_.daqSummary.ipAddress) : "—";
}

QString DashboardController::selectedDaqMac() const {
    return selectedSnapshot_.hasDaq ? QString::fromStdString(selectedSnapshot_.daqSummary.macAddress) : "—";
}

QString DashboardController::selectedChannelStatusText() const {
    return selectedSnapshot_.hasChannel
        ? QString::fromStdString(mdaq::channelStatusToString(selectedSnapshot_.channelSummary.status))
        : "UNSELECTED";
}

QString DashboardController::selectedChannelHealthColor() const {
    return selectedSnapshot_.hasChannel
        ? QString::fromStdString(mdaq::channelStatusToColor(selectedSnapshot_.channelSummary.status))
        : "none";
}

bool DashboardController::selectedChannelIsDown() const {
    return selectedSnapshot_.hasChannel && selectedSnapshot_.channelSummary.status == mdaq::ChannelStatus::Down;
}

qulonglong DashboardController::selectedChannelLatestCounter() const {
    return selectedSnapshot_.hasChannel ? static_cast<qulonglong>(selectedSnapshot_.channelSummary.latestCounterValue) : 0;
}

qulonglong DashboardController::selectedChannelSampleCount() const {
    return selectedSnapshot_.hasChannel ? static_cast<qulonglong>(selectedSnapshot_.channelSummary.totalSamplesReceived) : 0;
}

double DashboardController::selectedChannelEfficiency() const {
    return selectedSnapshot_.hasChannel ? static_cast<double>(selectedSnapshot_.channelSummary.latestEfficiency) : 0.0;
}

int DashboardController::selectedChannelMetricValue() const {
    return selectedSnapshot_.hasChannel ? static_cast<int>(selectedSnapshot_.channelSummary.latestMetricValue) : 0;
}
