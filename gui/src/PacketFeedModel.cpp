#include "PacketFeedModel.hpp"
#include "mdaq/PacketCodec.hpp"

#include <QDateTime>
#include <algorithm>
#include <iomanip>
#include <sstream>

PacketFeedModel::PacketFeedModel(const mdaq::PacketCaptureRing* captureRing, QObject* parent)
    : QAbstractListModel(parent), captureRing_(captureRing) {
    summarySnapshot_.reserve(kMaxDisplayedRows);
    displayedRows_.reserve(kMaxDisplayedRows);
    scratchRows_.reserve(kMaxDisplayedRows);
}

int PacketFeedModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return static_cast<int>(displayedRows_.size());
}

QVariant PacketFeedModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(displayedRows_.size())) {
        return {};
    }
    const DisplayRow& row = displayedRows_[static_cast<size_t>(index.row())];
    switch (role) {
        case PacketIdRole:       return static_cast<qulonglong>(row.packetId);
        case TimestampRole:      return row.timestamp;
        case DirectionRole:      return row.direction;
        case DaqLabelRole:       return row.daqLabel;
        case PeerEndpointRole:   return row.peerEndpoint;
        case SequenceNumberRole: return row.sequenceNumber;
        case ByteLengthRole:     return row.byteLength;
        case SummaryRole:        return row.summary;
        case HasErrorRole:       return row.hasError;
    }
    return {};
}

QHash<int, QByteArray> PacketFeedModel::roleNames() const {
    return {
        { PacketIdRole,       "packetId" },
        { TimestampRole,      "timestamp" },
        { DirectionRole,      "direction" },
        { DaqLabelRole,       "daqLabel" },
        { PeerEndpointRole,   "peerEndpoint" },
        { SequenceNumberRole, "sequenceNumber" },
        { ByteLengthRole,     "byteLength" },
        { SummaryRole,        "summary" },
        { HasErrorRole,       "hasError" }
    };
}

void PacketFeedModel::setDirectionFilter(int mode) {
    if (directionFilter_ == mode) return;
    directionFilter_ = mode;
    rebuildFilteredView(true);
    emit filterChanged();
}

void PacketFeedModel::setErrorsOnly(bool onlyErrors) {
    if (errorsOnly_ == onlyErrors) return;
    errorsOnly_ = onlyErrors;
    rebuildFilteredView(true);
    emit filterChanged();
}

void PacketFeedModel::setSearchFilter(const QString& searchText) {
    const QString trimmed = searchText.trimmed();
    if (searchFilter_ == trimmed) return;
    searchFilter_ = trimmed;
    rebuildFilteredView(true);
    emit filterChanged();
}

void PacketFeedModel::syncFromRing() {
    if (!captureRing_) return;
    const uint64_t latestId = captureRing_->latestPacketId();
    const uint64_t epoch    = captureRing_->clearEpoch();
    if (latestId == lastSyncedPacketId_ && epoch == lastClearEpoch_) return;

    const bool ringWasCleared = (epoch != lastClearEpoch_);
    lastSyncedPacketId_ = latestId;
    lastClearEpoch_     = epoch;

    captureRing_->snapshotSummaryNewestFirst(summarySnapshot_, kMaxDisplayedRows);
    rebuildFilteredView(ringWasCleared);
}

void PacketFeedModel::clearView() {
    beginResetModel();
    summarySnapshot_.clear();
    displayedRows_.clear();
    endResetModel();
    emit feedMetadataChanged();
}

QString PacketFeedModel::buildSummary(const mdaq::PacketSummaryMeta& packet) {
    if (packet.direction == mdaq::PacketDirection::Transmit) {
        QStringList labels;
        const size_t commandCount = std::min<size_t>(packet.transmitCommandCount, 4);
        for (size_t index = 0; index < commandCount; ++index) {
            const uint32_t commandWord = packet.transmitCommands[index];
            if (commandWord == mdaq::PacketCodec::kCommandCheckTopHalf)         labels << QStringLiteral("CHECK_TOP");
            else if (commandWord == mdaq::PacketCodec::kCommandCheckBottomHalf) labels << QStringLiteral("CHECK_BOT");
            else if (commandWord == mdaq::PacketCodec::kCommandFlush)           labels << QStringLiteral("FLUSH");
            else labels << QString("0x%1").arg(commandWord, 8, 16, QChar('0'));
        }
        return labels.isEmpty() ? QStringLiteral("TX CMD") : (QStringLiteral("CMD: ") + labels.join(QStringLiteral(" + ")));
    }

    QStringList parts;
    if (packet.counterGrainCount > 0)  parts << QString("%1x 0x0 Counter").arg(packet.counterGrainCount);
    if (packet.metricGrainCount > 0)   parts << QString("%1x 0x1 Metric").arg(packet.metricGrainCount);
    if (packet.statusGrainCount > 0)   parts << QString("%1x 0x8 Status").arg(packet.statusGrainCount);
    if (packet.flushGrainCount > 0)    parts << QString("%1x 0xF Flush").arg(packet.flushGrainCount);
    if (packet.checksumErrorCount > 0) parts << QString("%1x CSUM_ERR").arg(packet.checksumErrorCount);
    return parts.isEmpty() ? QStringLiteral("Empty/Unknown") : parts.join(QStringLiteral(", "));
}

bool PacketFeedModel::matchesFilter(
    const mdaq::PacketSummaryMeta& packet,
    const QString&                 summary,
    const QString&                 daqLabel,
    const QString&                 peerIp
) const {
    if (directionFilter_ == 1 && packet.direction != mdaq::PacketDirection::Receive) return false;
    if (directionFilter_ == 2 && packet.direction != mdaq::PacketDirection::Transmit) return false;
    if (errorsOnly_ && packet.checksumErrorCount == 0) return false;
    if (!searchFilter_.isEmpty()) {
        const QString sequenceText = QString::number(packet.sequenceNumber);
        if (!peerIp.contains(searchFilter_, Qt::CaseInsensitive) &&
            !daqLabel.contains(searchFilter_, Qt::CaseInsensitive) &&
            !sequenceText.contains(searchFilter_, Qt::CaseInsensitive) &&
            !summary.contains(searchFilter_, Qt::CaseInsensitive)) {
            return false;
        }
    }
    return true;
}

void PacketFeedModel::rebuildFilteredView(bool forceReset) {
    scratchRows_.clear();
    for (const auto& packet : summarySnapshot_) {
        const QString summary  = buildSummary(packet);
        const QString daqLabel = (packet.daqSlotId > 0) ? QString("DAQ %1").arg(packet.daqSlotId) : QStringLiteral("—");
        const QString peerIp   = QString::fromLatin1(packet.peerIp);
        if (!matchesFilter(packet, summary, daqLabel, peerIp)) continue;

        DisplayRow displayRow;
        displayRow.packetId       = packet.packetId;
        displayRow.timestamp      = QDateTime::fromMSecsSinceEpoch(packet.timestampMs).toString(QStringLiteral("HH:mm:ss.zzz"));
        displayRow.direction      = (packet.direction == mdaq::PacketDirection::Receive) ? QStringLiteral("RX") : QStringLiteral("TX");
        displayRow.daqLabel       = daqLabel;
        displayRow.peerEndpoint   = peerIp + QLatin1Char(':') + QString::number(packet.peerPort);
        displayRow.sequenceNumber = static_cast<int>(packet.sequenceNumber);
        displayRow.byteLength     = static_cast<int>(packet.totalByteLength);
        displayRow.summary        = summary;
        displayRow.hasError       = packet.checksumErrorCount > 0;
        scratchRows_.push_back(std::move(displayRow));
    }

    const size_t previousCount = displayedRows_.size();
    const size_t updatedCount  = scratchRows_.size();

    if (!forceReset && previousCount == updatedCount && updatedCount > 0) {
        displayedRows_.swap(scratchRows_);
        emit dataChanged(index(0), index(static_cast<int>(updatedCount) - 1));
        emit feedMetadataChanged();
        return;
    }

    if (!forceReset && updatedCount > previousCount) {
        beginInsertRows(QModelIndex(), static_cast<int>(previousCount), static_cast<int>(updatedCount) - 1);
        displayedRows_.swap(scratchRows_);
        endInsertRows();
        if (previousCount > 0) {
            emit dataChanged(index(0), index(static_cast<int>(previousCount) - 1));
        }
        emit feedMetadataChanged();
        return;
    }

    beginResetModel();
    displayedRows_.swap(scratchRows_);
    endResetModel();
    emit feedMetadataChanged();
}

QString PacketFeedModel::formatHexDump(qulonglong packetId) const {
    if (!captureRing_) return QStringLiteral("Select a packet row to inspect raw bytes.");
    mdaq::CapturedPacket packet;
    if (!captureRing_->copyPacketById(static_cast<uint64_t>(packetId), packet)) {
        return QString("Packet #%1 rolled out of the 1024-packet ring buffer.\nPause capture to inspect older packets.").arg(packetId);
    }

    std::ostringstream output;
    output << "Packet #" << packet.packetId
           << " | " << (packet.direction == mdaq::PacketDirection::Receive ? "RX (FPGA -> Host)" : "TX (Host -> FPGA)")
           << " | " << packet.peerIp << ":" << packet.peerPort
           << " | len=" << packet.totalByteLength << " bytes"
           << " | seq=" << packet.sequenceNumber << "\n\n";

    const size_t storedBytes = packet.storedByteLength;
    for (size_t rowOffset = 0; rowOffset < storedBytes; rowOffset += 16) {
        output << std::hex << std::setfill('0') << std::setw(4) << rowOffset << "  ";
        for (size_t column = 0; column < 16; ++column) {
            if (column == 8) output << ' ';
            if (rowOffset + column < storedBytes) {
                output << std::setw(2) << static_cast<unsigned>(packet.rawBytes[rowOffset + column]) << ' ';
            } else {
                output << "   ";
            }
        }
        output << " |";
        for (size_t column = 0; column < 16 && (rowOffset + column) < storedBytes; ++column) {
            const uint8_t byteValue = packet.rawBytes[rowOffset + column];
            output << ((byteValue >= 32 && byteValue <= 126) ? static_cast<char>(byteValue) : '.');
        }
        output << "|\n";
    }
    if (packet.totalByteLength > packet.storedByteLength) {
        output << "\n... truncated at " << packet.storedByteLength << " of " << packet.totalByteLength << " bytes ...";
    }
    return QString::fromStdString(output.str());
}

QString PacketFeedModel::formatDecodedFrames(qulonglong packetId) const {
    if (!captureRing_) return QStringLiteral("Select a packet row to view protocol dissection.");
    mdaq::CapturedPacket packet;
    if (!captureRing_->copyPacketById(static_cast<uint64_t>(packetId), packet)) {
        return QString("Packet #%1 rolled out of the 1024-packet ring buffer.\nPause capture to inspect older packets.").arg(packetId);
    }

    std::ostringstream output;
    output << "Envelope: >H seq=" << packet.sequenceNumber
           << " (0x" << std::hex << std::setfill('0') << std::setw(4) << packet.sequenceNumber << std::dec << ")\n";

    const size_t storedBytes = packet.storedByteLength;
    if (packet.direction == mdaq::PacketDirection::Transmit) {
        output << "Direction: Host -> FPGA 32-bit LE Commands\n";
        size_t commandIndex = 0;
        for (size_t byteOffset = 2; byteOffset + 4 <= storedBytes; byteOffset += 4, ++commandIndex) {
            const uint32_t commandWord =
                static_cast<uint32_t>(packet.rawBytes[byteOffset]) |
               (static_cast<uint32_t>(packet.rawBytes[byteOffset + 1]) << 8) |
               (static_cast<uint32_t>(packet.rawBytes[byteOffset + 2]) << 16) |
               (static_cast<uint32_t>(packet.rawBytes[byteOffset + 3]) << 24);
            const char* commandName = "UNKNOWN";
            if (commandWord == mdaq::PacketCodec::kCommandCheckTopHalf)         commandName = "CHECK_TOP (ch 0..39)";
            else if (commandWord == mdaq::PacketCodec::kCommandCheckBottomHalf) commandName = "CHECK_BOT (ch 40..79)";
            else if (commandWord == mdaq::PacketCodec::kCommandFlush)           commandName = "FLUSH";
            output << "  [" << commandIndex << "] 0x" << std::hex << std::setfill('0') << std::setw(8) << commandWord
                   << std::dec << "  " << commandName << "\n";
        }
        return QString::fromStdString(output.str());
    }

    output << "Direction: FPGA -> Host 64-bit Frames (hi32_le, lo32_le)\n";
    const size_t frameCount = (storedBytes >= 2) ? ((storedBytes - 2) / 8) : 0;
    for (size_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        const uint8_t* framePointer = packet.rawBytes.data() + 2 + (frameIndex * 8);
        const uint32_t upperWord =
            static_cast<uint32_t>(framePointer[0]) | (static_cast<uint32_t>(framePointer[1]) << 8) |
           (static_cast<uint32_t>(framePointer[2]) << 16) | (static_cast<uint32_t>(framePointer[3]) << 24);
        const uint32_t lowerWord =
            static_cast<uint32_t>(framePointer[4]) | (static_cast<uint32_t>(framePointer[5]) << 8) |
           (static_cast<uint32_t>(framePointer[6]) << 16) | (static_cast<uint32_t>(framePointer[7]) << 24);
        const uint64_t rawGrainWord = (static_cast<uint64_t>(upperWord) << 32) | static_cast<uint64_t>(lowerWord);
        const auto grain = mdaq::PacketCodec::decodeSingleGrain(rawGrainWord);

        output << "  [" << std::setw(2) << std::setfill(' ') << frameIndex << "] 0x"
               << std::hex << std::setfill('0') << std::setw(16) << rawGrainWord << std::dec << "  ";

        if (grain.kind == mdaq::GrainKind::CounterData) {
            output << "DTYPE 0x0 Counter  ch=" << static_cast<int>(grain.channelNumber)
                   << " count=" << grain.counterValue
                   << " csum5=" << (grain.checksumValid ? "OK" : "FAIL") << "\n";
        } else if (grain.kind == mdaq::GrainKind::MetricsData) {
            output << "DTYPE 0x1 Metric   ch=" << static_cast<int>(grain.channelNumber)
                   << " eff=" << std::fixed << std::setprecision(2) << grain.efficiencyPercent << "%"
                   << " val=" << grain.metricValue
                   << " csum5=" << (grain.checksumValid ? "OK" : "FAIL") << "\n";
        } else if (grain.kind == mdaq::GrainKind::CheckAck) {
            output << "DTYPE 0x8 Status   half=" << (grain.statusHalfIndex ? "BOT(40-79)" : "TOP(0-39)")
                   << " bmp=0x" << std::hex << std::setfill('0') << std::setw(10) << grain.channelHealthBitmap << std::dec
                   << " csum19=" << (grain.checksumValid ? "OK" : "FAIL") << "\n";
        } else if (grain.kind == mdaq::GrainKind::DummyFlush) {
            output << "DTYPE 0xF DummyFlush csum5=" << (grain.checksumValid ? "OK" : "FAIL") << "\n";
        } else {
            output << "DTYPE 0x" << std::hex << static_cast<int>(grain.dataType) << std::dec << " UNKNOWN\n";
        }
    }
    return QString::fromStdString(output.str());
}
