#include "mdaq/PacketCodec.hpp"

#include <cstring>

namespace mdaq {

namespace {

uint16_t readBigEndian16(const uint8_t* bytes) {
    return static_cast<uint16_t>(
        (static_cast<uint16_t>(bytes[0]) << 8) |
         static_cast<uint16_t>(bytes[1])
    );
}

uint32_t readLittleEndian32(const uint8_t* bytes) {
    return static_cast<uint32_t>(bytes[0]) |
          (static_cast<uint32_t>(bytes[1]) << 8) |
          (static_cast<uint32_t>(bytes[2]) << 16) |
          (static_cast<uint32_t>(bytes[3]) << 24);
}

void writeBigEndian16(uint8_t* destination, uint16_t value) {
    destination[0] = static_cast<uint8_t>((value >> 8) & 0xFFU);
    destination[1] = static_cast<uint8_t>(value & 0xFFU);
}

void writeLittleEndian32(uint8_t* destination, uint32_t value) {
    destination[0] = static_cast<uint8_t>(value & 0xFFU);
    destination[1] = static_cast<uint8_t>((value >> 8) & 0xFFU);
    destination[2] = static_cast<uint8_t>((value >> 16) & 0xFFU);
    destination[3] = static_cast<uint8_t>((value >> 24) & 0xFFU);
}

}

uint8_t PacketCodec::computeChecksum5(uint64_t rawGrainWord) {
    uint64_t remainingBits  = rawGrainWord >> 5;
    uint8_t  xorAccumulator = 0;
    for (int chunkIndex = 0; chunkIndex < 12; ++chunkIndex) {
        xorAccumulator ^= static_cast<uint8_t>(remainingBits & kChecksum5Mask);
        remainingBits >>= 5;
    }
    return xorAccumulator;
}

uint32_t PacketCodec::computeChecksum19(uint64_t rawGrainWord) {
    const uint64_t foldedBits = (rawGrainWord >> 19) ^ (rawGrainWord >> 38) ^ (rawGrainWord >> 57);
    return static_cast<uint32_t>(foldedBits & kStatusChecksum19Mask);
}

DecodedGrain PacketCodec::decodeSingleGrain(uint64_t rawGrainWord) {
    DecodedGrain grain;
    grain.dataType = static_cast<uint8_t>((rawGrainWord >> kDataTypeBitShift) & kDataTypeMask);

    if (grain.dataType == kDummyFlushTypeCode) {
        grain.kind          = GrainKind::DummyFlush;
        grain.checksum5     = static_cast<uint8_t>(rawGrainWord & kChecksum5Mask);
        grain.checksumValid = (computeChecksum5(rawGrainWord) == grain.checksum5);
        return grain;
    }

    if (grain.dataType == kCounterDataTypeCode) {
        grain.kind          = GrainKind::CounterData;
        grain.counterValue  = (rawGrainWord >> kCounterValueBitShift) & kCounterValueMask;
        grain.channelNumber = static_cast<uint8_t>((rawGrainWord >> kChannelNumberBitShift) & kChannelNumberMask);
        grain.checksum5     = static_cast<uint8_t>(rawGrainWord & kChecksum5Mask);
        grain.checksumValid = (computeChecksum5(rawGrainWord) == grain.checksum5);
        return grain;
    }

    if (grain.dataType == kMetricsDataTypeCode) {
        grain.kind = GrainKind::MetricsData;
        const uint32_t efficiencyBits = static_cast<uint32_t>(
            (rawGrainWord >> kEfficiencyBitShift) & kEfficiencyMask
        );
        float efficiencyPercent = 0.0f;
        std::memcpy(&efficiencyPercent, &efficiencyBits, sizeof(efficiencyPercent));
        grain.efficiencyPercent = efficiencyPercent;
        grain.metricValue       = static_cast<uint16_t>((rawGrainWord >> kMetricValueBitShift) & kMetricValueMask);
        grain.channelNumber     = static_cast<uint8_t>((rawGrainWord >> kChannelNumberBitShift) & kChannelNumberMask);
        grain.checksum5         = static_cast<uint8_t>(rawGrainWord & kChecksum5Mask);
        grain.checksumValid     = (computeChecksum5(rawGrainWord) == grain.checksum5);
        return grain;
    }

    if (grain.dataType == kCheckAckDataTypeCode) {
        grain.kind                = GrainKind::CheckAck;
        grain.statusHalfIndex     = static_cast<uint8_t>((rawGrainWord >> kStatusHalfBitShift) & 0x1ULL);
        grain.channelHealthBitmap = (rawGrainWord >> kStatusBitmapBitShift) & kStatusBitmapMask;
        grain.statusChecksum19    = static_cast<uint32_t>(rawGrainWord & kStatusChecksum19Mask);
        grain.checksumValid       = (computeChecksum19(rawGrainWord) == grain.statusChecksum19);
        return grain;
    }

    grain.kind          = GrainKind::Other;
    grain.checksumValid = false;
    return grain;
}

DecodedPacket PacketCodec::decodeDatagram(const uint8_t* rawBytes, size_t byteLength) {
    DecodedPacket decodedPacket;
    if (!rawBytes || byteLength < kSequenceHeaderBytes + kGrainBytes) {
        return decodedPacket;
    }

    decodedPacket.sequenceNumber = readBigEndian16(rawBytes);
    decodedPacket.validEnvelope  = true;

    const size_t payloadBytes = byteLength - kSequenceHeaderBytes;
    const size_t grainCount   = payloadBytes / kGrainBytes;
    decodedPacket.grains.reserve(grainCount);

    for (size_t grainIndex = 0; grainIndex < grainCount; ++grainIndex) {
        const uint8_t* grainPointer = rawBytes + kSequenceHeaderBytes + (grainIndex * kGrainBytes);
        const uint32_t upperWord    = readLittleEndian32(grainPointer);
        const uint32_t lowerWord    = readLittleEndian32(grainPointer + kCommandWordBytes);
        const uint64_t rawGrainWord = (static_cast<uint64_t>(upperWord) << 32) | static_cast<uint64_t>(lowerWord);

        const DecodedGrain grain = decodeSingleGrain(rawGrainWord);
        if (grain.kind == GrainKind::DummyFlush) {
            decodedPacket.dummyFlushes += 1;
            continue;
        }
        if (!grain.checksumValid) {
            decodedPacket.checksumErrors += 1;
            continue;
        }
        decodedPacket.grains.push_back(grain);
    }

    return decodedPacket;
}

std::vector<uint8_t> PacketCodec::encodeCommandPacket(
    uint16_t                     sequenceNumber,
    const std::vector<uint32_t>& commandWords
) {
    std::vector<uint8_t> commandBuffer(kSequenceHeaderBytes + commandWords.size() * kCommandWordBytes, 0);
    writeBigEndian16(commandBuffer.data(), sequenceNumber);
    for (size_t index = 0; index < commandWords.size(); ++index) {
        writeLittleEndian32(
            commandBuffer.data() + kSequenceHeaderBytes + (index * kCommandWordBytes),
            commandWords[index]
        );
    }
    return commandBuffer;
}

std::vector<uint8_t> PacketCodec::encodeChannelCheckRequest(uint16_t sequenceNumber, uint8_t channelNumber) {
    const uint32_t checkCommand = (channelNumber >= kChannelsPerStatusHalf)
        ? kCommandCheckBottomHalf
        : kCommandCheckTopHalf;
    return encodeCommandPacket(sequenceNumber, { checkCommand, kCommandFlush });
}

std::vector<uint8_t> PacketCodec::encodeFullStatusCheckRequest(uint16_t sequenceNumber) {
    return encodeCommandPacket(sequenceNumber, { kCommandCheckTopHalf, kCommandCheckBottomHalf, kCommandFlush });
}

std::vector<uint8_t> PacketCodec::encodeFlushRequest(uint16_t sequenceNumber) {
    return encodeCommandPacket(sequenceNumber, { kCommandFlush });
}

}
