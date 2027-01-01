#include "DaqListModel.hpp"

#include <QVariantMap>

DaqListModel::DaqListModel(QObject* parent) : QAbstractListModel(parent) {}

int DaqListModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return static_cast<int>(rows_.size());
}

QVariant DaqListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const CachedRow& row = rows_[static_cast<size_t>(index.row())];
    switch (role) {
        case SlotIdRole:              return static_cast<int>(row.slotId);
        case AliasRole:               return row.alias;
        case IpAddressRole:           return row.ipAddress;
        case MacAddressRole:          return row.macAddress;
        case HealthStateRole:         return row.healthState;
        case PacketsReceivedRole:     return static_cast<qulonglong>(row.packetsReceived);
        case GrainsPerSecondRole:     return row.grainsPerSecond;
        case SequenceErrorsRole:      return static_cast<qulonglong>(row.sequenceErrors);
        case ChecksumErrorsRole:      return static_cast<qulonglong>(row.checksumErrors);
        case ChannelCountRole:        return row.channelCount;
        case HealthyChannelCountRole: return row.healthyCount;
        case UnknownChannelCountRole: return row.unknownCount;
        case DownChannelCountRole:    return row.downCount;
        case ChannelCellsRole:        return row.channelCells;
    }
    return {};
}

QHash<int, QByteArray> DaqListModel::roleNames() const {
    return {
        { SlotIdRole,              "slotId" },
        { AliasRole,               "alias" },
        { IpAddressRole,           "ipAddress" },
        { MacAddressRole,          "macAddress" },
        { HealthStateRole,         "healthState" },
        { PacketsReceivedRole,     "packetsReceived" },
        { GrainsPerSecondRole,     "grainsPerSecond" },
        { SequenceErrorsRole,      "sequenceErrors" },
        { ChecksumErrorsRole,      "checksumErrors" },
        { ChannelCountRole,        "channelCount" },
        { HealthyChannelCountRole, "healthyChannelCount" },
        { UnknownChannelCountRole, "unknownChannelCount" },
        { DownChannelCountRole,    "downChannelCount" },
        { ChannelCellsRole,        "channelCells" }
    };
}

QVariantList DaqListModel::buildChannelCells(const mdaq::DaqSummary& record) {
    static const QString kChannelNumberKey = QStringLiteral("channelNumber");
    static const QString kStatusKey        = QStringLiteral("status");
    static const QString kLatestCounterKey = QStringLiteral("latestCounter");

    QVariantList cells;
    cells.reserve(80);
    for (const auto& channelRecord : record.channels) {
        if (!channelRecord.seen) continue;
        QVariantMap cell;
        cell.insert(kChannelNumberKey, static_cast<int>(channelRecord.channelNumber));
        cell.insert(kStatusKey,        static_cast<int>(channelRecord.status));
        cell.insert(kLatestCounterKey, static_cast<qulonglong>(channelRecord.latestCounterValue));
        cells.append(cell);
    }
    return cells;
}

DaqListModel::CachedRow DaqListModel::buildRow(const mdaq::DaqSummary& record, bool includeChannelCells) {
    CachedRow row;
    row.slotId          = record.slotId;
    row.alias           = QString::fromStdString(record.alias());
    row.ipAddress       = QString::fromStdString(record.ipAddress);
    row.macAddress      = QString::fromStdString(record.macAddress);
    row.packetsReceived = record.totalPacketsReceived;
    row.grainsPerSecond = record.grainsPerSecond;
    row.sequenceErrors  = record.sequenceErrorCount;
    row.checksumErrors  = record.checksumErrorCount;

    bool hasDownChannel    = false;
    bool hasUnknownChannel = false;
    for (const auto& channelRecord : record.channels) {
        if (!channelRecord.seen) continue;
        ++row.channelCount;
        if (channelRecord.status == mdaq::ChannelStatus::Optimal) {
            ++row.healthyCount;
        } else if (channelRecord.status == mdaq::ChannelStatus::Unknown) {
            ++row.unknownCount;
            hasUnknownChannel = true;
        } else {
            ++row.downCount;
            hasDownChannel = true;
        }
    }
    row.healthState = hasDownChannel    ? QStringLiteral("red")
                    : hasUnknownChannel ? QStringLiteral("yellow")
                                        : QStringLiteral("green");

    if (includeChannelCells) {
        row.channelCells = buildChannelCells(record);
        row.cellsBuilt   = true;
    }
    return row;
}

void DaqListModel::applySnapshot(const std::vector<mdaq::DaqSummary>& snapshot, bool includeChannelCells) {
    bool structureMatches = (snapshot.size() == rows_.size());
    if (structureMatches) {
        for (size_t rowIndex = 0; rowIndex < snapshot.size(); ++rowIndex) {
            if (snapshot[rowIndex].slotId != rows_[rowIndex].slotId) {
                structureMatches = false;
                break;
            }
        }
    }

    if (!structureMatches) {
        beginResetModel();
        rows_.clear();
        rows_.reserve(snapshot.size());
        for (const auto& record : snapshot) {
            rows_.push_back(buildRow(record, includeChannelCells));
        }
        endResetModel();
        return;
    }

    for (size_t rowIndex = 0; rowIndex < snapshot.size(); ++rowIndex) {
        const auto& record = snapshot[rowIndex];
        auto& row          = rows_[rowIndex];
        const int activeCh = static_cast<int>(record.activeChannelCount());
        const bool identityChanged =
            QString::fromStdString(record.ipAddress)  != row.ipAddress ||
            QString::fromStdString(record.macAddress) != row.macAddress;
        const bool metricsChanged =
            identityChanged ||
            record.totalPacketsReceived != row.packetsReceived ||
            record.grainsPerSecond      != row.grainsPerSecond ||
            record.sequenceErrorCount   != row.sequenceErrors ||
            record.checksumErrorCount   != row.checksumErrors ||
            activeCh != row.channelCount;
        const bool needsCellRebuild = includeChannelCells && (metricsChanged || !row.cellsBuilt);

        if (!metricsChanged && !needsCellRebuild) continue;

        QVariantList preservedCells;
        const bool hadBuiltCells = row.cellsBuilt;
        if (!includeChannelCells && hadBuiltCells) {
            preservedCells = std::move(row.channelCells);
        }

        row = buildRow(record, includeChannelCells);
        if (!includeChannelCells && hadBuiltCells) {
            row.channelCells = std::move(preservedCells);
            row.cellsBuilt   = false;
        }

        const QModelIndex modelIndex = index(static_cast<int>(rowIndex));
        if (includeChannelCells) {
            emit dataChanged(modelIndex, modelIndex);
        } else {
            static const QList<int> summaryRoles = {
                IpAddressRole, MacAddressRole,
                HealthStateRole, PacketsReceivedRole, GrainsPerSecondRole,
                SequenceErrorsRole, ChecksumErrorsRole, ChannelCountRole,
                HealthyChannelCountRole, UnknownChannelCountRole, DownChannelCountRole
            };
            emit dataChanged(modelIndex, modelIndex, summaryRoles);
        }
    }
}
