#include "mdaq/DaqRegistry.hpp"
#include "mdaq/PacketCodec.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>

namespace mdaq {

namespace {

inline uint16_t readBigEndian16(const uint8_t* bytes) {
    return static_cast<uint16_t>((static_cast<uint16_t>(bytes[0]) << 8) | bytes[1]);
}

inline uint32_t readLittleEndian32(const uint8_t* bytes) {
    return static_cast<uint32_t>(bytes[0]) |
          (static_cast<uint32_t>(bytes[1]) << 8) |
          (static_cast<uint32_t>(bytes[2]) << 16) |
          (static_cast<uint32_t>(bytes[3]) << 24);
}

}

DaqRegistry::DaqRegistry(const RuntimeConfig& config) : config_(config) {}

void DaqRegistry::updateConfig(const RuntimeConfig& config) {
    std::lock_guard<std::mutex> lock(registryMutex_);
    config_ = config;
    revision_.fetch_add(1, std::memory_order_release);
}

uint64_t DaqRegistry::buildIdentityKey(uint32_t ipv4NetworkOrder, uint64_t macPacked) {
    if (macPacked != 0) return (1ULL << 63) | macPacked;
    return static_cast<uint64_t>(ipv4NetworkOrder);
}

uint32_t DaqRegistry::findLowestAvailableSlotIdLocked() const {
    for (uint32_t candidateSlot = 1; candidateSlot <= config_.maxRegistrySlots; ++candidateSlot) {
        if (recordsBySlotId_.find(candidateSlot) == recordsBySlotId_.end()) return candidateSlot;
    }
    return 0;
}

bool DaqRegistry::updateLearnedLinkInfo(uint32_t ipv4NetworkOrder, uint64_t macPacked, uint32_t interfaceIndex) {
    if (ipv4NetworkOrder == 0 || macPacked == 0) return false;
    std::lock_guard<std::mutex> lock(registryMutex_);

    const uint64_t macKey = buildIdentityKey(ipv4NetworkOrder, macPacked);
    uint32_t targetSlot = 0;

    if (const auto byMac = slotIdByIdentityKey_.find(macKey); byMac != slotIdByIdentityKey_.end()) {
        targetSlot = byMac->second;
    } else {
        for (const auto& [slotId, rec] : recordsBySlotId_) {
            if (rec.ipv4NetworkOrder == ipv4NetworkOrder && rec.macPacked == 0) {
                targetSlot = slotId;
                break;
            }
        }
    }
    if (targetSlot == 0) return false;

    DaqRecord& daq = recordsBySlotId_[targetSlot];
    bool changed = false;

    if (daq.macPacked != macPacked) {
        slotIdByIdentityKey_.erase(buildIdentityKey(daq.ipv4NetworkOrder, daq.macPacked));
        daq.macPacked  = macPacked;
        daq.macAddress = formatMacFromPacked(macPacked);
        slotIdByIdentityKey_[macKey] = targetSlot;
        dirtyOnDisk_ = true;
        changed      = true;
    }
    if (interfaceIndex != 0 && daq.receiveInterfaceIndex != interfaceIndex) {
        daq.receiveInterfaceIndex = interfaceIndex;
        changed = true;
    }

    if (changed) revision_.fetch_add(1, std::memory_order_release);
    return changed;
}

void DaqRegistry::ingestRawBatch(
    const RawUdpFrame*     frames,
    size_t                 frameCount,
    PacketCaptureRing*     optionalCaptureRing,
    uint16_t               localPort,
    std::vector<uint32_t>& outTouchedSlots
) {
    outTouchedSlots.clear();
    if (!frames || frameCount == 0) return;

    const int64_t nowMs      = currentEpochMilliseconds();
    const bool    captureOn  = optionalCaptureRing && optionalCaptureRing->isEnabled();
    const uint8_t maxChannel = static_cast<uint8_t>(std::min<uint32_t>(config_.defaultChannelCount, DaqRecord::kMaxChannels));

    std::lock_guard<std::mutex> lock(registryMutex_);

    for (size_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        const RawUdpFrame& frame = frames[frameIndex];
        if (frame.payloadLength < PacketCodec::kSequenceHeaderBytes + PacketCodec::kGrainBytes) {
            if (captureOn) {
                optionalCaptureRing->recordReceivedSummary(
                    nowMs, 0, formatIpv4FromNetworkOrder(frame.senderIpv4NetworkOrder),
                    frame.senderPort, localPort, 0, 0, 0, 0, 0, 0,
                    frame.payload.data(), frame.payloadLength
                );
            }
            continue;
        }

        const uint64_t identityKey = buildIdentityKey(frame.senderIpv4NetworkOrder, frame.senderMacPacked);
        uint32_t assignedSlotId    = 0;

        if (frame.senderMacPacked != 0) {
            if (const auto existing = slotIdByIdentityKey_.find(identityKey); existing != slotIdByIdentityKey_.end()) {
                assignedSlotId = existing->second;
            } else {
                // Upgrade an existing IP-only slot in-place once its Ethernet MAC is learned
                for (const auto& [slotId, rec] : recordsBySlotId_) {
                    if (rec.ipv4NetworkOrder == frame.senderIpv4NetworkOrder && rec.macPacked == 0) {
                        assignedSlotId = slotId;
                        slotIdByIdentityKey_.erase(buildIdentityKey(rec.ipv4NetworkOrder, 0));
                        slotIdByIdentityKey_[identityKey] = assignedSlotId;
                        break;
                    }
                }
            }
        } else {
            // In udp_socket mode without MAC, match any existing slot with this IP so its stored MAC is preserved
            for (const auto& [slotId, rec] : recordsBySlotId_) {
                if (rec.ipv4NetworkOrder == frame.senderIpv4NetworkOrder) {
                    assignedSlotId = slotId;
                    break;
                }
            }
            if (assignedSlotId == 0) {
                if (const auto existing = slotIdByIdentityKey_.find(identityKey); existing != slotIdByIdentityKey_.end()) {
                    assignedSlotId = existing->second;
                }
            }
        }

        if (assignedSlotId == 0) {
            assignedSlotId = findLowestAvailableSlotIdLocked();
            if (assignedSlotId == 0) continue;

            DaqRecord freshRecord;
            freshRecord.slotId                = assignedSlotId;
            freshRecord.ipv4NetworkOrder      = frame.senderIpv4NetworkOrder;
            freshRecord.macPacked             = frame.senderMacPacked;
            freshRecord.ipAddress             = formatIpv4FromNetworkOrder(frame.senderIpv4NetworkOrder);
            freshRecord.macAddress            = formatMacFromPacked(frame.senderMacPacked);
            freshRecord.sourcePort            = frame.senderPort;
            freshRecord.receiveInterfaceIndex = frame.interfaceIndex;
            recordsBySlotId_[assignedSlotId]  = std::move(freshRecord);
            slotIdByIdentityKey_[identityKey] = assignedSlotId;
            dirtyOnDisk_ = true;
        }

        DaqRecord& daq = recordsBySlotId_[assignedSlotId];
        if (daq.ipv4NetworkOrder != frame.senderIpv4NetworkOrder) {
            daq.ipv4NetworkOrder = frame.senderIpv4NetworkOrder;
            daq.ipAddress        = formatIpv4FromNetworkOrder(frame.senderIpv4NetworkOrder);
            dirtyOnDisk_         = true;
        }
        if (frame.senderMacPacked != 0 && daq.macPacked != frame.senderMacPacked) {
            slotIdByIdentityKey_.erase(buildIdentityKey(daq.ipv4NetworkOrder, daq.macPacked));
            daq.macPacked  = frame.senderMacPacked;
            daq.macAddress = formatMacFromPacked(frame.senderMacPacked);
            slotIdByIdentityKey_[buildIdentityKey(daq.ipv4NetworkOrder, daq.macPacked)] = assignedSlotId;
            dirtyOnDisk_ = true;
        }

        const uint16_t sequenceNumber = readBigEndian16(frame.payload.data());
        daq.sourcePort = frame.senderPort;
        if (frame.interfaceIndex != 0) {
            daq.receiveInterfaceIndex = frame.interfaceIndex;
        }
        daq.lastSeenEpochMs       = nowMs;
        daq.totalPacketsReceived += 1;

        if (daq.hasReceivedFirstPacket) {
            const uint16_t expectedSequence = static_cast<uint16_t>(daq.lastReceivedSequenceNumber + 1U);
            if (sequenceNumber != expectedSequence) daq.sequenceErrorCount += 1;
        }
        daq.lastReceivedSequenceNumber = sequenceNumber;
        daq.hasReceivedFirstPacket     = true;

        const size_t grainCount = (frame.payloadLength - PacketCodec::kSequenceHeaderBytes) / PacketCodec::kGrainBytes;
        uint16_t counterGrainCount  = 0;
        uint16_t metricGrainCount   = 0;
        uint16_t statusGrainCount   = 0;
        uint16_t flushGrainCount    = 0;
        uint16_t checksumErrorCount = 0;
        uint64_t validGrainCount    = 0;

        for (size_t grainIndex = 0; grainIndex < grainCount; ++grainIndex) {
            const uint8_t* grainPointer = frame.payload.data() + PacketCodec::kSequenceHeaderBytes + (grainIndex * PacketCodec::kGrainBytes);
            const uint32_t upperWord    = readLittleEndian32(grainPointer);
            const uint32_t lowerWord    = readLittleEndian32(grainPointer + PacketCodec::kCommandWordBytes);
            const uint64_t rawGrainWord = (static_cast<uint64_t>(upperWord) << 32) | static_cast<uint64_t>(lowerWord);

            const DecodedGrain grain = PacketCodec::decodeSingleGrain(rawGrainWord);
            if (grain.kind == GrainKind::DummyFlush) {
                ++flushGrainCount;
                continue;
            }
            if (!grain.checksumValid) {
                ++checksumErrorCount;
                continue;
            }

            ++validGrainCount;

            if (grain.kind == GrainKind::CounterData) {
                ++counterGrainCount;
                if (grain.channelNumber >= maxChannel) continue;
                ChannelRecord& channel = daq.channels[grain.channelNumber];
                channel.channelNumber = grain.channelNumber;
                channel.seen          = true;
                if (channel.status == ChannelStatus::Down) continue;

                channel.latestCounterValue   = grain.counterValue;
                channel.totalSamplesReceived += 1;
                channel.lastSeenEpochMs      = nowMs;
                channel.counterHistory.push(grain.counterValue);
            } else if (grain.kind == GrainKind::MetricsData) {
                ++metricGrainCount;
                if (grain.channelNumber >= maxChannel) continue;
                ChannelRecord& channel = daq.channels[grain.channelNumber];
                channel.channelNumber = grain.channelNumber;
                channel.seen          = true;
                if (channel.status == ChannelStatus::Down) continue;

                channel.latestEfficiency   = grain.efficiencyPercent;
                channel.latestMetricValue  = grain.metricValue;
                channel.totalMetricSamples += 1;
                channel.lastSeenEpochMs    = nowMs;
                channel.efficiencyHistory.push(grain.efficiencyPercent);
                channel.metricHistory.push(grain.metricValue);
            } else if (grain.kind == GrainKind::CheckAck) {
                ++statusGrainCount;
                const uint8_t baseChannelNumber = static_cast<uint8_t>(
                    grain.statusHalfIndex * PacketCodec::kChannelsPerStatusHalf
                );
                for (uint8_t bitIndex = 0; bitIndex < PacketCodec::kChannelsPerStatusHalf; ++bitIndex) {
                    const uint8_t channelNumber = static_cast<uint8_t>(baseChannelNumber + bitIndex);
                    if (channelNumber >= maxChannel) continue;
                    const bool channelIsUp = ((grain.channelHealthBitmap >> bitIndex) & 0x1ULL) != 0;

                    ChannelRecord& channel = daq.channels[channelNumber];
                    channel.channelNumber   = channelNumber;
                    channel.seen            = true;
                    channel.lastSeenEpochMs = nowMs;
                    channel.status          = channelIsUp ? ChannelStatus::Optimal : ChannelStatus::Down;
                }
            }
        }

        daq.totalGrainsReceived                 += validGrainCount;
        daq.checksumErrorCount                  += checksumErrorCount;
        grainsSinceLastRateTick_[assignedSlotId] += validGrainCount;

        if (captureOn) {
            optionalCaptureRing->recordReceivedSummary(
                nowMs, assignedSlotId, daq.ipAddress, frame.senderPort, localPort,
                sequenceNumber, counterGrainCount, metricGrainCount, statusGrainCount,
                flushGrainCount, checksumErrorCount, frame.payload.data(), frame.payloadLength
            );
        }

        if (std::find(outTouchedSlots.begin(), outTouchedSlots.end(), assignedSlotId) == outTouchedSlots.end()) {
            outTouchedSlots.push_back(assignedSlotId);
        }
    }

    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<uint32_t> DaqRegistry::evictTimedOutDaqs() {
    std::lock_guard<std::mutex> lock(registryMutex_);

    const int64_t nowMs     = currentEpochMilliseconds();
    const int64_t timeoutMs = static_cast<int64_t>(config_.daqTimeoutSeconds) * 1000;

    std::vector<uint32_t> evictedSlots;
    for (const auto& [slotId, record] : recordsBySlotId_) {
        if ((nowMs - record.lastSeenEpochMs) > timeoutMs) {
            evictedSlots.push_back(slotId);
        }
    }
    if (evictedSlots.empty()) return evictedSlots;

    for (uint32_t slotId : evictedSlots) {
        const auto recordEntry = recordsBySlotId_.find(slotId);
        if (recordEntry != recordsBySlotId_.end()) {
            const uint64_t identityKey = buildIdentityKey(
                recordEntry->second.ipv4NetworkOrder, recordEntry->second.macPacked
            );
            slotIdByIdentityKey_.erase(identityKey);
            recordsBySlotId_.erase(recordEntry);
            grainsSinceLastRateTick_.erase(slotId);
        }
    }
    dirtyOnDisk_ = true;
    saveToDiskLocked();
    revision_.fetch_add(1, std::memory_order_release);
    return evictedSlots;
}

void DaqRegistry::updateRollingRates(double elapsedWindowSeconds) {
    if (elapsedWindowSeconds <= 0.0) return;
    std::lock_guard<std::mutex> lock(registryMutex_);
    bool anyRateChanged = false;
    for (auto& [slotId, record] : recordsBySlotId_) {
        const uint64_t recentGrains = grainsSinceLastRateTick_[slotId];
        grainsSinceLastRateTick_[slotId] = 0;
        const double updatedRate = static_cast<double>(recentGrains) / elapsedWindowSeconds;
        if (updatedRate != record.grainsPerSecond) {
            record.grainsPerSecond = updatedRate;
            anyRateChanged = true;
        }
    }
    if (anyRateChanged) revision_.fetch_add(1, std::memory_order_release);
}

void DaqRegistry::syncToDiskIfDirty() {
    std::lock_guard<std::mutex> lock(registryMutex_);
    if (dirtyOnDisk_) saveToDiskLocked();
}

std::optional<DaqSummary> DaqRegistry::findBySlotId(uint32_t slotId) const {
    std::lock_guard<std::mutex> lock(registryMutex_);
    const auto entry = recordsBySlotId_.find(slotId);
    return (entry == recordsBySlotId_.end()) ? std::nullopt : std::optional<DaqSummary>(entry->second.toSummary());
}

AggregateStats DaqRegistry::computeAggregateStatsLocked() const {
    AggregateStats stats;
    stats.activeDaqCount   = static_cast<uint32_t>(recordsBySlotId_.size());
    stats.maxRegistrySlots = config_.maxRegistrySlots;

    for (const auto& [slotId, record] : recordsBySlotId_) {
        stats.totalPackets          += record.totalPacketsReceived;
        stats.totalGrains           += record.totalGrainsReceived;
        stats.aggregateGrainsPerSec += record.grainsPerSecond;
        stats.totalSequenceErrors   += record.sequenceErrorCount;
        stats.totalChecksumErrors   += record.checksumErrorCount;
        for (const auto& channel : record.channels) {
            if (!channel.seen) continue;
            switch (channel.status) {
                case ChannelStatus::Optimal: stats.healthyChannelCount++; break;
                case ChannelStatus::Unknown: stats.unknownChannelCount++; break;
                case ChannelStatus::Down:    stats.downChannelCount++;    break;
            }
        }
    }
    return stats;
}

std::vector<DaqSummary> DaqRegistry::snapshotAllSummaries(AggregateStats* outStats) const {
    std::lock_guard<std::mutex> lock(registryMutex_);
    if (outStats) *outStats = computeAggregateStatsLocked();

    std::vector<DaqSummary> sortedSummaries;
    sortedSummaries.reserve(recordsBySlotId_.size());
    for (const auto& [slotId, record] : recordsBySlotId_) {
        sortedSummaries.push_back(record.toSummary());
    }
    std::sort(sortedSummaries.begin(), sortedSummaries.end(), [](const DaqSummary& left, const DaqSummary& right) {
        return left.slotId < right.slotId;
    });
    return sortedSummaries;
}

bool DaqRegistry::snapshotSelectedChannel(
    int&                     inOutSlotId,
    int&                     inOutChannelNumber,
    size_t                   maxHistorySamples,
    SelectedChannelSnapshot& outSnapshot,
    AggregateStats*          outStats
) const {
    std::lock_guard<std::mutex> lock(registryMutex_);
    if (outStats) *outStats = computeAggregateStatsLocked();

    outSnapshot.hasDaq     = false;
    outSnapshot.hasChannel = false;
    outSnapshot.availableChannels.clear();
    outSnapshot.counterValues.clear();
    outSnapshot.efficiencyValues.clear();
    outSnapshot.metricValues.clear();

    if (recordsBySlotId_.empty()) return false;

    bool selectionChanged = false;
    auto daqEntry = (inOutSlotId > 0)
        ? recordsBySlotId_.find(static_cast<uint32_t>(inOutSlotId))
        : recordsBySlotId_.end();

    if (daqEntry == recordsBySlotId_.end()) {
        uint32_t lowestSlotId = UINT32_MAX;
        for (const auto& [slotId, record] : recordsBySlotId_) {
            if (slotId < lowestSlotId) lowestSlotId = slotId;
        }
        daqEntry           = recordsBySlotId_.find(lowestSlotId);
        inOutSlotId        = static_cast<int>(lowestSlotId);
        inOutChannelNumber = -1;
        selectionChanged   = true;
    }

    const DaqRecord& sourceDaq = daqEntry->second;
    outSnapshot.daqSummary = sourceDaq.toSummary();
    outSnapshot.hasDaq     = true;

    for (size_t index = 0; index < DaqRecord::kMaxChannels; ++index) {
        if (sourceDaq.channels[index].seen) {
            outSnapshot.availableChannels.push_back(static_cast<int>(index));
        }
    }

    if (inOutChannelNumber < 0 && !outSnapshot.availableChannels.empty()) {
        inOutChannelNumber = outSnapshot.availableChannels.front();
        selectionChanged   = true;
    }

    if (inOutChannelNumber >= 0 && static_cast<size_t>(inOutChannelNumber) < DaqRecord::kMaxChannels) {
        const ChannelRecord& channel = sourceDaq.channels[static_cast<size_t>(inOutChannelNumber)];
        if (channel.seen) {
            outSnapshot.channelSummary = static_cast<const ChannelSummary&>(channel);
            outSnapshot.hasChannel     = true;
            channel.counterHistory.copyOrderedTo(outSnapshot.counterValues, maxHistorySamples);
            channel.efficiencyHistory.copyOrderedTo(outSnapshot.efficiencyValues, maxHistorySamples);
            channel.metricHistory.copyOrderedTo(outSnapshot.metricValues, maxHistorySamples);
        }
    }
    return selectionChanged;
}

AggregateStats DaqRegistry::computeAggregateStats() const {
    std::lock_guard<std::mutex> lock(registryMutex_);
    return computeAggregateStatsLocked();
}

bool DaqRegistry::loadFromDisk() {
    std::lock_guard<std::mutex> lock(registryMutex_);
    std::ifstream inputFile(config_.registryFilePath);
    if (!inputFile.is_open()) return false;

    recordsBySlotId_.clear();
    slotIdByIdentityKey_.clear();

    const int64_t bootGraceTimestampMs = currentEpochMilliseconds();
    std::string line;
    while (std::getline(inputFile, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream columns(line);
        std::string slotText, ipText, macText, portText;
        if (std::getline(columns, slotText, '|') && std::getline(columns, ipText, '|') &&
            std::getline(columns, macText, '|')  && std::getline(columns, portText, '|')) {
            try {
                DaqRecord restored;
                restored.slotId           = static_cast<uint32_t>(std::stoul(slotText));
                restored.ipAddress        = ipText;
                restored.macAddress       = macText;
                restored.ipv4NetworkOrder = parseIpv4ToNetworkOrder(ipText);
                restored.macPacked        = parseMacToPacked(macText);
                restored.sourcePort       = static_cast<uint16_t>(std::stoul(portText));
                restored.lastSeenEpochMs  = bootGraceTimestampMs;
                const uint64_t identityKey = buildIdentityKey(restored.ipv4NetworkOrder, restored.macPacked);
                recordsBySlotId_[restored.slotId] = std::move(restored);
                slotIdByIdentityKey_[identityKey] = restored.slotId;
            } catch (...) {}
        }
    }
    dirtyOnDisk_ = false;
    revision_.fetch_add(1, std::memory_order_release);
    return true;
}

bool DaqRegistry::saveToDisk() const {
    std::lock_guard<std::mutex> lock(registryMutex_);
    return saveToDiskLocked();
}

bool DaqRegistry::saveToDiskLocked() const {
    std::ofstream outputFile(config_.registryFilePath, std::ios::trunc);
    if (!outputFile.is_open()) return false;
    outputFile << "# slotId|ipAddress|macAddress|sourcePort\n";
    for (const auto& [slotId, record] : recordsBySlotId_) {
        outputFile << record.slotId << "|" << record.ipAddress << "|"
                   << record.macAddress << "|" << record.sourcePort << "\n";
    }
    dirtyOnDisk_ = false;
    return true;
}

void DaqRegistry::clearAll() {
    std::lock_guard<std::mutex> lock(registryMutex_);
    recordsBySlotId_.clear();
    slotIdByIdentityKey_.clear();
    grainsSinceLastRateTick_.clear();
    dirtyOnDisk_ = true;
    saveToDiskLocked();
    revision_.fetch_add(1, std::memory_order_release);
}

}
