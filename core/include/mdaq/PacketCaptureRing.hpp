#pragma once

#include "mdaq/Types.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace mdaq {

struct PacketSummaryMeta {
    uint64_t        packetId             = 0;
    int64_t         timestampMs          = 0;
    PacketDirection direction            = PacketDirection::Receive;
    uint32_t        daqSlotId            = 0;
    char            peerIp[46]{};
    uint16_t        peerPort             = 0;
    uint16_t        sequenceNumber       = 0;
    uint16_t        totalByteLength      = 0;
    uint16_t        counterGrainCount    = 0;
    uint16_t        metricGrainCount     = 0;
    uint16_t        statusGrainCount     = 0;
    uint16_t        flushGrainCount      = 0;
    uint16_t        checksumErrorCount   = 0;
    uint16_t        transmitCommandCount = 0;
    uint32_t        transmitCommands[4]{};
};

class PacketCaptureRing {
public:
    static constexpr size_t kCapacity = 1024;

    PacketCaptureRing() : packetBuffer_(kCapacity) {}

    void setEnabled(bool enabled) {
        captureEnabled_.store(enabled, std::memory_order_relaxed);
    }

    bool isEnabled() const {
        return captureEnabled_.load(std::memory_order_relaxed);
    }

    uint64_t latestPacketId() const {
        return nextPacketId_.load(std::memory_order_acquire);
    }

    uint64_t totalCapturedCount() const {
        return totalCapturedPackets_.load(std::memory_order_relaxed);
    }

    void clear() {
        std::lock_guard<std::mutex> lock(ringMutex_);
        nextWriteIndex_    = 0;
        storedPacketCount_ = 0;
        clearEpoch_.fetch_add(1, std::memory_order_release);
    }

    uint64_t clearEpoch() const {
        return clearEpoch_.load(std::memory_order_acquire);
    }

    void recordReceivedSummary(
        int64_t            timestampMs,
        uint32_t           daqSlotId,
        const std::string& peerIp,
        uint16_t           peerPort,
        uint16_t           localPort,
        uint16_t           sequenceNumber,
        uint16_t           counterGrainCount,
        uint16_t           metricGrainCount,
        uint16_t           statusGrainCount,
        uint16_t           flushGrainCount,
        uint16_t           checksumErrorCount,
        const uint8_t*     rawBytes,
        size_t             rawByteLength
    ) {
        if (!captureEnabled_.load(std::memory_order_relaxed) || !rawBytes || rawByteLength == 0) return;

        std::lock_guard<std::mutex> lock(ringMutex_);
        CapturedPacket& slot = packetBuffer_[nextWriteIndex_];
        slot.packetId             = nextPacketId_.fetch_add(1, std::memory_order_relaxed) + 1;
        slot.timestampMs          = timestampMs;
        slot.direction            = PacketDirection::Receive;
        slot.daqSlotId            = daqSlotId;
        copyIpString(slot.peerIp, sizeof(slot.peerIp), peerIp);
        slot.peerPort             = peerPort;
        slot.localPort            = localPort;
        slot.sequenceNumber       = sequenceNumber;
        slot.totalByteLength      = static_cast<uint16_t>(std::min<size_t>(rawByteLength, 65535));
        slot.storedByteLength     = static_cast<uint16_t>(std::min<size_t>(rawByteLength, CapturedPacket::kMaxStoredBytes));
        slot.counterGrainCount    = counterGrainCount;
        slot.metricGrainCount     = metricGrainCount;
        slot.statusGrainCount     = statusGrainCount;
        slot.flushGrainCount      = flushGrainCount;
        slot.checksumErrorCount   = checksumErrorCount;
        slot.transmitCommandCount = 0;
        std::memcpy(slot.rawBytes.data(), rawBytes, slot.storedByteLength);

        nextWriteIndex_ = (nextWriteIndex_ + 1) % kCapacity;
        if (storedPacketCount_ < kCapacity) ++storedPacketCount_;
        totalCapturedPackets_.fetch_add(1, std::memory_order_relaxed);
    }

    void recordTransmittedPacket(
        int64_t            timestampMs,
        uint32_t           daqSlotId,
        const std::string& peerIp,
        uint16_t           peerPort,
        uint16_t           localPort,
        uint16_t           sequenceNumber,
        const uint8_t*     rawBytes,
        size_t             rawByteLength
    ) {
        if (!captureEnabled_.load(std::memory_order_relaxed) || !rawBytes || rawByteLength == 0) return;

        const uint16_t commandCount = (rawByteLength >= 2) ? static_cast<uint16_t>((rawByteLength - 2) / 4) : 0;

        std::lock_guard<std::mutex> lock(ringMutex_);
        CapturedPacket& slot = packetBuffer_[nextWriteIndex_];
        slot.packetId             = nextPacketId_.fetch_add(1, std::memory_order_relaxed) + 1;
        slot.timestampMs          = timestampMs;
        slot.direction            = PacketDirection::Transmit;
        slot.daqSlotId            = daqSlotId;
        copyIpString(slot.peerIp, sizeof(slot.peerIp), peerIp);
        slot.peerPort             = peerPort;
        slot.localPort            = localPort;
        slot.sequenceNumber       = sequenceNumber;
        slot.totalByteLength      = static_cast<uint16_t>(std::min<size_t>(rawByteLength, 65535));
        slot.storedByteLength     = static_cast<uint16_t>(std::min<size_t>(rawByteLength, CapturedPacket::kMaxStoredBytes));
        slot.counterGrainCount    = 0;
        slot.metricGrainCount     = 0;
        slot.statusGrainCount     = 0;
        slot.flushGrainCount      = 0;
        slot.checksumErrorCount   = 0;
        slot.transmitCommandCount = commandCount;
        std::memcpy(slot.rawBytes.data(), rawBytes, slot.storedByteLength);

        nextWriteIndex_ = (nextWriteIndex_ + 1) % kCapacity;
        if (storedPacketCount_ < kCapacity) ++storedPacketCount_;
        totalCapturedPackets_.fetch_add(1, std::memory_order_relaxed);
    }

    void snapshotSummaryNewestFirst(std::vector<PacketSummaryMeta>& destinationSummaries, size_t maxPackets = 300) const {
        std::lock_guard<std::mutex> lock(ringMutex_);
        const size_t copyCount = std::min(storedPacketCount_, maxPackets);
        destinationSummaries.clear();
        destinationSummaries.reserve(copyCount);

        for (size_t offset = 0; offset < copyCount; ++offset) {
            const size_t ringIndex = (nextWriteIndex_ + kCapacity - 1 - offset) % kCapacity;
            const CapturedPacket& captured = packetBuffer_[ringIndex];

            PacketSummaryMeta summary{};
            summary.packetId             = captured.packetId;
            summary.timestampMs          = captured.timestampMs;
            summary.direction            = captured.direction;
            summary.daqSlotId            = captured.daqSlotId;
            std::memcpy(summary.peerIp, captured.peerIp, sizeof(summary.peerIp));
            summary.peerPort             = captured.peerPort;
            summary.sequenceNumber       = captured.sequenceNumber;
            summary.totalByteLength      = captured.totalByteLength;
            summary.counterGrainCount    = captured.counterGrainCount;
            summary.metricGrainCount     = captured.metricGrainCount;
            summary.statusGrainCount     = captured.statusGrainCount;
            summary.flushGrainCount      = captured.flushGrainCount;
            summary.checksumErrorCount   = captured.checksumErrorCount;
            summary.transmitCommandCount = captured.transmitCommandCount;

            if (captured.direction == PacketDirection::Transmit) {
                const size_t availableCommands = (captured.storedByteLength >= 2) ? (captured.storedByteLength - 2) / 4 : 0;
                const size_t previewCount = std::min<size_t>(4, availableCommands);
                for (size_t cmdIndex = 0; cmdIndex < previewCount; ++cmdIndex) {
                    const size_t byteOffset = 2 + cmdIndex * 4;
                    summary.transmitCommands[cmdIndex] =
                        static_cast<uint32_t>(captured.rawBytes[byteOffset]) |
                       (static_cast<uint32_t>(captured.rawBytes[byteOffset + 1]) << 8) |
                       (static_cast<uint32_t>(captured.rawBytes[byteOffset + 2]) << 16) |
                       (static_cast<uint32_t>(captured.rawBytes[byteOffset + 3]) << 24);
                }
            }
            destinationSummaries.push_back(summary);
        }
    }

    bool copyPacketById(uint64_t packetId, CapturedPacket& outPacket) const {
        std::lock_guard<std::mutex> lock(ringMutex_);
        for (size_t offset = 0; offset < storedPacketCount_; ++offset) {
            const size_t ringIndex = (nextWriteIndex_ + kCapacity - 1 - offset) % kCapacity;
            if (packetBuffer_[ringIndex].packetId == packetId) {
                outPacket = packetBuffer_[ringIndex];
                return true;
            }
        }
        return false;
    }

private:
    static void copyIpString(char* destination, size_t destinationSize, const std::string& sourceIp) {
        const size_t copyLength = std::min(sourceIp.size(), destinationSize - 1);
        std::memcpy(destination, sourceIp.data(), copyLength);
        destination[copyLength] = '\0';
    }

    mutable std::mutex          ringMutex_;
    std::vector<CapturedPacket> packetBuffer_;
    size_t                      nextWriteIndex_    = 0;
    size_t                      storedPacketCount_ = 0;
    std::atomic<bool>           captureEnabled_{false};
    std::atomic<uint64_t>       nextPacketId_{0};
    std::atomic<uint64_t>       totalCapturedPackets_{0};
    std::atomic<uint64_t>       clearEpoch_{0};
};

}
