#pragma once

#include "mdaq/PacketCaptureRing.hpp"
#include <QAbstractListModel>
#include <QString>
#include <vector>

class PacketFeedModel : public QAbstractListModel {
    Q_OBJECT

    Q_PROPERTY(int displayedCount READ displayedCount NOTIFY feedMetadataChanged)
    Q_PROPERTY(int directionFilter READ directionFilter WRITE setDirectionFilter NOTIFY filterChanged)
    Q_PROPERTY(bool errorsOnly READ errorsOnly WRITE setErrorsOnly NOTIFY filterChanged)
    Q_PROPERTY(QString searchFilter READ searchFilter WRITE setSearchFilter NOTIFY filterChanged)

public:
    enum Roles {
        PacketIdRole = Qt::UserRole + 1,
        TimestampRole,
        DirectionRole,
        DaqLabelRole,
        PeerEndpointRole,
        SequenceNumberRole,
        ByteLengthRole,
        SummaryRole,
        HasErrorRole
    };

    explicit PacketFeedModel(const mdaq::PacketCaptureRing* captureRing, QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int     displayedCount() const { return static_cast<int>(displayedRows_.size()); }
    int     directionFilter() const { return directionFilter_; }
    bool    errorsOnly() const { return errorsOnly_; }
    QString searchFilter() const { return searchFilter_; }

    void setDirectionFilter(int mode);
    void setErrorsOnly(bool onlyErrors);
    void setSearchFilter(const QString& searchText);

    void syncFromRing();
    void clearView();

    Q_INVOKABLE QString formatHexDump(qulonglong packetId) const;
    Q_INVOKABLE QString formatDecodedFrames(qulonglong packetId) const;

signals:
    void feedMetadataChanged();
    void filterChanged();

private:
    struct DisplayRow {
        uint64_t packetId       = 0;
        QString  timestamp;
        QString  direction;
        QString  daqLabel;
        QString  peerEndpoint;
        int      sequenceNumber = 0;
        int      byteLength     = 0;
        QString  summary;
        bool     hasError       = false;
    };

    static QString buildSummary(const mdaq::PacketSummaryMeta& packet);
    bool           matchesFilter(
        const mdaq::PacketSummaryMeta& packet,
        const QString&                 summary,
        const QString&                 daqLabel,
        const QString&                 peerIp
    ) const;
    void           rebuildFilteredView(bool forceReset);

    static constexpr size_t kMaxDisplayedRows = 300;

    const mdaq::PacketCaptureRing*       captureRing_ = nullptr;
    std::vector<mdaq::PacketSummaryMeta> summarySnapshot_;
    std::vector<DisplayRow>              displayedRows_;
    std::vector<DisplayRow>              scratchRows_;

    uint64_t lastSyncedPacketId_ = 0;
    uint64_t lastClearEpoch_     = 0;

    int     directionFilter_ = 0;
    bool    errorsOnly_      = false;
    QString searchFilter_;
};
