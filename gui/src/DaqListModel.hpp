#pragma once

#include "mdaq/Types.hpp"
#include <QAbstractListModel>
#include <QString>
#include <QVariantList>
#include <vector>

class DaqListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        SlotIdRole = Qt::UserRole + 1,
        AliasRole,
        IpAddressRole,
        MacAddressRole,
        HealthStateRole,
        PacketsReceivedRole,
        GrainsPerSecondRole,
        SequenceErrorsRole,
        ChecksumErrorsRole,
        ChannelCountRole,
        HealthyChannelCountRole,
        UnknownChannelCountRole,
        DownChannelCountRole,
        ChannelCellsRole
    };

    explicit DaqListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void applySnapshot(const std::vector<mdaq::DaqSummary>& snapshot, bool includeChannelCells);

private:
    struct CachedRow {
        uint32_t     slotId          = 0;
        QString      alias;
        QString      ipAddress;
        QString      macAddress;
        QString      healthState;
        uint64_t     packetsReceived = 0;
        double       grainsPerSecond = 0.0;
        uint64_t     sequenceErrors  = 0;
        uint64_t     checksumErrors  = 0;
        int          channelCount    = 0;
        int          healthyCount    = 0;
        int          unknownCount    = 0;
        int          downCount       = 0;
        QVariantList channelCells;
        bool         cellsBuilt      = false;
    };

    static CachedRow    buildRow(const mdaq::DaqSummary& record, bool includeChannelCells);
    static QVariantList buildChannelCells(const mdaq::DaqSummary& record);

    std::vector<CachedRow> rows_;
};
