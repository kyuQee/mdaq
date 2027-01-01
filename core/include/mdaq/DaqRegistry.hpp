#pragma once

#include "mdaq/PacketCaptureRing.hpp"
#include "mdaq/PlatformSocket.hpp"
#include "mdaq/Types.hpp"
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace mdaq {

struct SelectedChannelSnapshot {
    DaqSummary          daqSummary;
    ChannelSummary      channelSummary;
    std::vector<int>    availableChannels;
    std::vector<double> counterValues;
    std::vector<double> efficiencyValues;
    std::vector<double> metricValues;
    bool                hasDaq     = false;
    bool                hasChannel = false;
};

class DaqRegistry {
public:
    explicit DaqRegistry(const RuntimeConfig& config);
    void updateConfig(const RuntimeConfig& config);

    void ingestRawBatch(
        const RawUdpFrame*     frames,
        size_t                 frameCount,
        PacketCaptureRing*     optionalCaptureRing,
        uint16_t               localPort,
        std::vector<uint32_t>& outTouchedSlots
    );

    bool updateLearnedLinkInfo(uint32_t ipv4NetworkOrder, uint64_t macPacked, uint32_t interfaceIndex);

    std::vector<uint32_t> evictTimedOutDaqs();
    void updateRollingRates(double elapsedWindowSeconds);
    void syncToDiskIfDirty();

    uint64_t revision() const { return revision_.load(std::memory_order_acquire); }

    std::optional<DaqSummary> findBySlotId(uint32_t slotId) const;
    std::vector<DaqSummary>   snapshotAllSummaries(AggregateStats* outStats = nullptr) const;
    AggregateStats            computeAggregateStats() const;

    bool snapshotSelectedChannel(
        int&                     inOutSlotId,
        int&                     inOutChannelNumber,
        size_t                   maxHistorySamples,
        SelectedChannelSnapshot& outSnapshot,
        AggregateStats*          outStats = nullptr
    ) const;

    bool loadFromDisk();
    bool saveToDisk() const;
    void clearAll();

private:
    static uint64_t buildIdentityKey(uint32_t ipv4NetworkOrder, uint64_t macPacked);
    uint32_t        findLowestAvailableSlotIdLocked() const;
    bool            saveToDiskLocked() const;
    AggregateStats  computeAggregateStatsLocked() const;

    RuntimeConfig                             config_;
    mutable std::mutex                        registryMutex_;
    mutable bool                              dirtyOnDisk_ = false;
    std::atomic<uint64_t>                     revision_{0};
    std::unordered_map<uint32_t, DaqRecord>   recordsBySlotId_;
    std::unordered_map<uint64_t, uint32_t>    slotIdByIdentityKey_;
    std::unordered_map<uint32_t, uint64_t>    grainsSinceLastRateTick_;
};

}
