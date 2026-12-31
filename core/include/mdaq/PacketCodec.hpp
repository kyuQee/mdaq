#pragma once

#include "mdaq/Types.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mdaq {

class PacketCodec {
public:
    static constexpr size_t   kSequenceHeaderBytes    = 2;
    static constexpr size_t   kCommandWordBytes       = 4;
    static constexpr size_t   kGrainBytes             = 8;

    static constexpr uint32_t kDataTypeBitShift       = 60;
    static constexpr uint64_t kDataTypeMask           = 0x0FULL;
    static constexpr uint8_t  kCounterDataTypeCode    = 0x0;
    static constexpr uint8_t  kMetricsDataTypeCode    = 0x1;
    static constexpr uint8_t  kCheckAckDataTypeCode   = 0x8;
    static constexpr uint8_t  kDummyFlushTypeCode     = 0xF;

    static constexpr uint32_t kCounterValueBitShift   = 12;
    static constexpr uint64_t kCounterValueMask       = 0x0000FFFFFFFFFFFFULL;
    static constexpr uint32_t kEfficiencyBitShift     = 28;
    static constexpr uint64_t kEfficiencyMask         = 0xFFFFFFFFULL;
    static constexpr uint32_t kMetricValueBitShift    = 12;
    static constexpr uint64_t kMetricValueMask        = 0xFFFFULL;
    static constexpr uint32_t kChannelNumberBitShift  = 5;
    static constexpr uint64_t kChannelNumberMask      = 0x7FULL;
    static constexpr uint64_t kChecksum5Mask          = 0x1FULL;

    static constexpr uint32_t kStatusHalfBitShift     = 59;
    static constexpr uint32_t kStatusBitmapBitShift   = 19;
    static constexpr uint64_t kStatusBitmapMask       = 0x000000FFFFFFFFFFULL;
    static constexpr uint32_t kStatusChecksum19Mask   = 0x7FFFFU;
    static constexpr uint8_t  kChannelsPerStatusHalf  = 40;

    static constexpr uint32_t kCommandCheckTopHalf    = 0x08000000U;
    static constexpr uint32_t kCommandCheckBottomHalf = 0x08800000U;
    static constexpr uint32_t kCommandFlush           = 0x00000000U;

    static uint8_t  computeChecksum5(uint64_t rawGrainWord);
    static uint32_t computeChecksum19(uint64_t rawGrainWord);

    static DecodedGrain  decodeSingleGrain(uint64_t rawGrainWord);
    static DecodedPacket decodeDatagram(const uint8_t* rawBytes, size_t byteLength);

    static std::vector<uint8_t> encodeCommandPacket(
        uint16_t                     sequenceNumber,
        const std::vector<uint32_t>& commandWords
    );

    static std::vector<uint8_t> encodeChannelCheckRequest(uint16_t sequenceNumber, uint8_t channelNumber);
    static std::vector<uint8_t> encodeFullStatusCheckRequest(uint16_t sequenceNumber);
    static std::vector<uint8_t> encodeFlushRequest(uint16_t sequenceNumber);
};

}
