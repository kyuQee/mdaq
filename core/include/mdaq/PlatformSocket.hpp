#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mdaq {

class SocketSubsystemGuard {
public:
    SocketSubsystemGuard();
    ~SocketSubsystemGuard();
    SocketSubsystemGuard(const SocketSubsystemGuard&) = delete;
    SocketSubsystemGuard& operator=(const SocketSubsystemGuard&) = delete;
};

struct ReceivedDatagram {
    std::string senderIp;
    std::string senderMac;
    uint16_t    senderPort     = 0;
    size_t      byteCount      = 0;
    uint32_t    interfaceIndex = 0;
};

struct RawUdpFrame {
    uint32_t senderIpv4NetworkOrder = 0;
    uint64_t senderMacPacked        = 0;
    uint16_t senderPort             = 0;
    uint32_t interfaceIndex         = 0;
    uint16_t payloadLength          = 0;
    std::array<uint8_t, 1500> payload{};
};

class UdpSocket {
public:
    UdpSocket();
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    bool bindToPort(
        uint16_t           port,
        const std::string& bindAddress     = "0.0.0.0",
        bool               reuseAddress    = true,
        int                recvBufferBytes = 8 * 1024 * 1024,
        std::string*       outError        = nullptr
    );
    bool openUnbound();
    bool setReceiveTimeoutMs(uint32_t timeoutMs);

    bool receiveDatagram(uint8_t* buffer, size_t bufferCapacity, ReceivedDatagram& outMetadata);
    bool sendDatagram(const std::string& destinationIp, uint16_t destinationPort, const uint8_t* data, size_t byteLength);

    void closeSocket();
    bool isOpen() const;

private:
    intptr_t socketHandle_;
};

class RawEthernetSocket {
public:
    static constexpr size_t kMaxBatchSize = 64;

    RawEthernetSocket();
    ~RawEthernetSocket();
    RawEthernetSocket(const RawEthernetSocket&) = delete;
    RawEthernetSocket& operator=(const RawEthernetSocket&) = delete;

    bool openForUdpPort(
        uint16_t           targetUdpPort,
        const std::string& interfaceName,
        std::string&       outErrorMessage
    );
    bool setReceiveTimeoutMs(uint32_t timeoutMs);

    size_t receiveUdpPayloadBatch(RawUdpFrame* outFrames, size_t maxFrames);
    bool sendUdpFrame(
        uint32_t           interfaceIndex,
        const std::string& destinationMac,
        const std::string& destinationIp,
        uint16_t           sourcePort,
        uint16_t           destinationPort,
        const uint8_t*     payloadData,
        size_t             payloadLength
    );

    void closeSocket();
    bool isOpen() const;
    std::string boundInterfaceSummary() const { return boundInterfaceSummary_; }

private:
    struct WinPcapState;

    intptr_t                      socketHandle_;
    uint16_t                      targetUdpPort_    = 0;
    uint32_t                      receiveTimeoutMs_ = 100;
    std::string                   boundInterfaceSummary_;
    std::vector<uint8_t>          rawBatchBuffer_;
    std::unique_ptr<WinPcapState> winPcap_;
};

std::string formatIpv4FromNetworkOrder(uint32_t ipv4NetworkOrder);
uint32_t    parseIpv4ToNetworkOrder(const std::string& ipv4Text);
std::string formatMacFromPacked(uint64_t macPacked);
uint64_t    parseMacToPacked(const std::string& macText);
std::string resolveMacAddressFromArpCache(const std::string& ipv4Address);
int64_t     currentEpochMilliseconds();

}
