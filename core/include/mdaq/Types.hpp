#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mdaq {

enum class CaptureMode : uint8_t {
    KernelBypass    = 0,
    KernelUdpSocket = 1
};

enum class GrainKind : uint8_t {
    CounterData = 0x0,
    MetricsData = 0x1,
    CheckAck    = 0x8,
    DummyFlush  = 0xF,
    Other       = 0xE
};

enum class ChannelStatus : uint8_t {
    Down    = 0,
    Unknown = 1,
    Optimal = 2
};

enum class PacketDirection : uint8_t {
    Receive  = 0,
    Transmit = 1
};

inline std::string channelStatusToString(ChannelStatus status) {
    switch (status) {
        case ChannelStatus::Down:    return "DOWN";
        case ChannelStatus::Unknown: return "UNKNOWN";
        case ChannelStatus::Optimal: return "OPTIMAL";
    }
    return "UNKNOWN";
}

inline std::string channelStatusToColor(ChannelStatus status) {
    switch (status) {
        case ChannelStatus::Down:    return "red";
        case ChannelStatus::Unknown: return "yellow";
        case ChannelStatus::Optimal: return "green";
    }
    return "yellow";
}

template <typename T, size_t Capacity>
class FixedRingBuffer {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    static constexpr size_t kCapacity = Capacity;
    static constexpr size_t kMask     = Capacity - 1;

    void push(T value) {
        if (storage_.empty()) storage_.resize(kCapacity);
        storage_[writeIndex_] = value;
        writeIndex_ = (writeIndex_ + 1) & kMask;
        if (count_ < kCapacity) ++count_;
    }

    size_t size() const { return count_; }
    bool   empty() const { return count_ == 0; }

    void copyOrderedTo(std::vector<double>& out, size_t maxSamples = 0) const {
        out.clear();
        if (count_ == 0 || storage_.empty()) return;
        const size_t takeCount = (maxSamples == 0 || maxSamples > count_) ? count_ : maxSamples;
        out.reserve(takeCount);
        const size_t startIndex = (writeIndex_ + kCapacity - takeCount) & kMask;
        for (size_t offset = 0; offset < takeCount; ++offset) {
            out.push_back(static_cast<double>(storage_[(startIndex + offset) & kMask]));
        }
    }

    void clear() {
        writeIndex_ = 0;
        count_      = 0;
    }

private:
    std::vector<T> storage_;
    size_t         writeIndex_ = 0;
    size_t         count_      = 0;
};

struct DecodedGrain {
    uint8_t   dataType            = 0;
    GrainKind kind                = GrainKind::Other;
    uint64_t  counterValue        = 0;
    float     efficiencyPercent   = 0.0f;
    uint16_t  metricValue         = 0;
    uint8_t   channelNumber       = 0;
    uint8_t   checksum5           = 0;
    uint8_t   statusHalfIndex     = 0;
    uint64_t  channelHealthBitmap = 0;
    uint32_t  statusChecksum19    = 0;
    bool      checksumValid       = true;
};

struct DecodedPacket {
    uint16_t                  sequenceNumber = 0;
    std::vector<DecodedGrain> grains;
    uint64_t                  checksumErrors = 0;
    uint64_t                  dummyFlushes   = 0;
    bool                      validEnvelope  = false;
};

struct CapturedPacket {
    static constexpr size_t kMaxStoredBytes = 1500;

    uint64_t        packetId             = 0;
    int64_t         timestampMs          = 0;
    PacketDirection direction            = PacketDirection::Receive;
    uint32_t        daqSlotId            = 0;
    char            peerIp[46]{};
    uint16_t        peerPort             = 0;
    uint16_t        localPort            = 0;
    uint16_t        sequenceNumber       = 0;
    uint16_t        totalByteLength      = 0;
    uint16_t        storedByteLength     = 0;
    uint16_t        counterGrainCount    = 0;
    uint16_t        metricGrainCount     = 0;
    uint16_t        statusGrainCount     = 0;
    uint16_t        flushGrainCount      = 0;
    uint16_t        checksumErrorCount   = 0;
    uint16_t        transmitCommandCount = 0;
    std::array<uint8_t, kMaxStoredBytes> rawBytes{};
};

struct RuntimeConfig {
#ifdef _WIN32
    CaptureMode captureMode          = CaptureMode::KernelUdpSocket;
#else
    CaptureMode captureMode          = CaptureMode::KernelBypass;
#endif
    std::string captureInterface     = "auto";
    std::string udpBindAddress       = "0.0.0.0";
    uint16_t    udpListenPort        = 5000;
    uint16_t    daqCommandPort       = 5000;
    uint16_t    controlPort          = 19800;
    bool        enableControlServer  = true;
    bool        udpReuseAddress      = true;
    uint32_t    udpRecvBufferKb      = 8192;
    uint32_t    socketTimeoutMs      = 100;
    uint32_t    daqTimeoutSeconds    = 15;
    bool        autoProbeEnabled     = true;
    uint32_t    autoProbeIntervalSec = 15;
    uint32_t    maxRegistrySlots     = 64;
    uint32_t    defaultChannelCount  = 80;
    bool        persistRegistry      = true;
    std::string registryFilePath     = "daq_registry.dat";
    uint32_t    uiRefreshMs          = 250;
    uint32_t    graphRefreshMs       = 66;
};

struct ChannelSummary {
    uint8_t       channelNumber        = 0;
    bool          seen                 = false;
    ChannelStatus status               = ChannelStatus::Unknown;
    uint64_t      latestCounterValue   = 0;
    uint64_t      totalSamplesReceived = 0;
    float         latestEfficiency     = 0.0f;
    uint16_t      latestMetricValue    = 0;
    uint64_t      totalMetricSamples   = 0;
    int64_t       lastSeenEpochMs      = 0;
};

struct ChannelRecord : ChannelSummary {
    static constexpr size_t kHistoryCapacity = 8192;

    FixedRingBuffer<uint64_t, kHistoryCapacity> counterHistory;
    FixedRingBuffer<float,    kHistoryCapacity> efficiencyHistory;
    FixedRingBuffer<uint16_t, kHistoryCapacity> metricHistory;
};

struct DaqSummary {
    static constexpr size_t kMaxChannels = 128;

    uint32_t    slotId                     = 0;
    std::string ipAddress;
    std::string macAddress;
    uint32_t    ipv4NetworkOrder           = 0;
    uint64_t    macPacked                  = 0;
    uint16_t    sourcePort                 = 0;
    uint32_t    receiveInterfaceIndex      = 0;
    int64_t     lastSeenEpochMs            = 0;
    uint64_t    totalPacketsReceived       = 0;
    uint64_t    totalGrainsReceived        = 0;
    double      grainsPerSecond            = 0.0;
    uint16_t    lastReceivedSequenceNumber = 0;
    bool        hasReceivedFirstPacket     = false;
    uint64_t    sequenceErrorCount         = 0;
    uint64_t    checksumErrorCount         = 0;

    std::array<ChannelSummary, kMaxChannels> channels{};

    std::string alias() const {
        return "DAQ " + std::to_string(slotId);
    }

    size_t activeChannelCount() const {
        size_t active = 0;
        for (const auto& ch : channels) {
            if (ch.seen) ++active;
        }
        return active;
    }
};

struct DaqRecord {
    static constexpr size_t kMaxChannels = 128;

    uint32_t    slotId                     = 0;
    std::string ipAddress;
    std::string macAddress;
    uint32_t    ipv4NetworkOrder           = 0;
    uint64_t    macPacked                  = 0;
    uint16_t    sourcePort                 = 0;
    uint32_t    receiveInterfaceIndex      = 0;
    int64_t     lastSeenEpochMs            = 0;
    uint64_t    totalPacketsReceived       = 0;
    uint64_t    totalGrainsReceived        = 0;
    double      grainsPerSecond            = 0.0;
    uint16_t    lastReceivedSequenceNumber = 0;
    bool        hasReceivedFirstPacket     = false;
    uint64_t    sequenceErrorCount         = 0;
    uint64_t    checksumErrorCount         = 0;

    std::array<ChannelRecord, kMaxChannels> channels{};

    std::string alias() const {
        return "DAQ " + std::to_string(slotId);
    }

    DaqSummary toSummary() const {
        DaqSummary summary;
        summary.slotId                     = slotId;
        summary.ipAddress                  = ipAddress;
        summary.macAddress                 = macAddress;
        summary.ipv4NetworkOrder           = ipv4NetworkOrder;
        summary.macPacked                  = macPacked;
        summary.sourcePort                 = sourcePort;
        summary.receiveInterfaceIndex      = receiveInterfaceIndex;
        summary.lastSeenEpochMs            = lastSeenEpochMs;
        summary.totalPacketsReceived       = totalPacketsReceived;
        summary.totalGrainsReceived        = totalGrainsReceived;
        summary.grainsPerSecond            = grainsPerSecond;
        summary.lastReceivedSequenceNumber = lastReceivedSequenceNumber;
        summary.hasReceivedFirstPacket     = hasReceivedFirstPacket;
        summary.sequenceErrorCount         = sequenceErrorCount;
        summary.checksumErrorCount         = checksumErrorCount;
        for (size_t index = 0; index < kMaxChannels; ++index) {
            summary.channels[index] = static_cast<const ChannelSummary&>(channels[index]);
        }
        return summary;
    }
};

struct AggregateStats {
    uint32_t activeDaqCount        = 0;
    uint32_t maxRegistrySlots      = 64;
    uint64_t totalPackets          = 0;
    uint64_t totalGrains           = 0;
    double   aggregateGrainsPerSec = 0.0;
    uint64_t totalSequenceErrors   = 0;
    uint64_t totalChecksumErrors   = 0;
    uint32_t healthyChannelCount   = 0;
    uint32_t unknownChannelCount   = 0;
    uint32_t downChannelCount      = 0;
};

}
