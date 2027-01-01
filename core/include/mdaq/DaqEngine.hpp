#pragma once

#include "mdaq/DaqRegistry.hpp"
#include "mdaq/PacketCaptureRing.hpp"
#include "mdaq/PlatformSocket.hpp"
#include "mdaq/Types.hpp"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>

namespace mdaq {

class DaqEngine {
public:
    explicit DaqEngine(const RuntimeConfig& config);
    ~DaqEngine();

    bool start(bool enableLocalControlServer = true);
    bool reconfigure(const RuntimeConfig& newConfig, bool enableLocalControlServer = true);
    void stop();
    bool isRunning() const;

    bool        isUsingKernelBypass() const { return usingKernelBypass_; }
    std::string activeTransportLabel() const { return activeTransportLabel_; }
    std::string startupWarningMessage() const { return startupWarningMessage_; }

    bool sendChannelCheckRequest(uint32_t daqSlotId, uint8_t channelNumber, std::string& statusSummary);
    bool sendFullStatusCheck(uint32_t daqSlotId, std::string& statusSummary);
    bool sendFlushRequest(uint32_t daqSlotId, std::string& statusSummary);
    std::string executeControlCommand(const std::string& rawCommandLine);

    const RuntimeConfig&     config() const { return config_; }
    DaqRegistry&             registry() { return registry_; }
    const DaqRegistry&       registry() const { return registry_; }
    PacketCaptureRing&       captureRing() { return captureRing_; }
    const PacketCaptureRing& captureRing() const { return captureRing_; }

    static bool sendLocalControlQuery(
        uint16_t           controlPort,
        const std::string& commandLine,
        std::string&       outResponse,
        uint32_t           timeoutMs = 500
    );

private:
    void     ethernetReceiveLoop();
    void     passiveMacSnifferLoop();
    void     maintenanceLoop();
    void     localControlLoop();
    uint16_t nextTransmitSequenceForSlot(uint32_t slotId);
    uint16_t resolveCommandPort(const DaqSummary& record) const;
    bool     transmitCommandToDaq(const DaqSummary& record, uint16_t targetPort, const std::vector<uint8_t>& packetBytes);

    SocketSubsystemGuard socketGuard_;
    RuntimeConfig        config_;
    DaqRegistry          registry_;
    PacketCaptureRing    captureRing_;
    RawEthernetSocket    rawEthernetSocket_;
    RawEthernetSocket    passiveMacSniffer_;
    UdpSocket            udpSocket_;
    UdpSocket            controlSocket_;

    bool        usingKernelBypass_    = false;
    bool        passiveSnifferActive_ = false;
    std::string activeTransportLabel_;
    std::string startupWarningMessage_;

    std::mutex                                               transmitSequenceMutex_;
    std::unordered_map<uint32_t, uint16_t>                   transmitSequenceBySlot_;
    mutable std::mutex                                       learnedLinkMutex_;
    std::unordered_map<uint32_t, std::pair<uint64_t, uint32_t>> learnedLinkByIp_;

    std::atomic<bool> running_{false};
    std::thread       ethernetThread_;
    std::thread       passiveSnifferThread_;
    std::thread       maintenanceThread_;
    std::thread       controlThread_;
};

}
