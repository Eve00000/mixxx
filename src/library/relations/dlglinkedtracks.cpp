#include "library/relations/dlglinkedtracks.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QMap>
#include <QPointer>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

#include "library/dao/relationsdao.h"
#include "library/library.h"
#include "library/relations/relationformat.h"
#include "library/relations/relationsortitem.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "moc_dlglinkedtracks.cpp"
#include "track/track.h"

namespace {
constexpr int kColumnRelationType = 0;
constexpr int kColumnGroup = 1;
constexpr int kColumnGroupComment = 2;
constexpr int kColumnArtist = 3;
constexpr int kColumnTitle = 4;
constexpr int kColumnAlbum = 5;
constexpr int kColumnFileType = 6;
constexpr int kColumnYear = 7;
constexpr int kColumnBPM = 8;
constexpr int kColumnKey = 9;
constexpr int kColumnComment = 10;
constexpr int kColumnCount = 11;

// Data of the first item of a row: the linked track and the group of the row
constexpr int kRoleLinkedTrackId = Qt::UserRole;
constexpr int kRoleGroupId = Qt::UserRole + 1;

QByteArray s_lastGeometry;

// BPM with 2 decimals, right aligned like in the track table
RelationSortItem* makeBpmItem(const RelationsDao::TrackRelationRow& relationRow) {
    auto* pItem = new RelationSortItem(relationformat::bpm(relationRow.bpm), true);
    pItem->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
    return pItem;
}

// Key in the notation chosen by the user, with the key colour when enabled.
// Sorts on the leading number first, so 8A comes before 10A.
RelationSortItem* makeKeyItem(const RelationsDao::TrackRelationRow& relationRow) {
    auto* pItem = new RelationSortItem(
            relationformat::key(relationRow.key, relationRow.keyId), true);
    const QColor color = relationformat::keyColor(relationRow.keyId);
    if (color.isValid()) {
        pItem->setData(Qt::DecorationRole, relationformat::colorSwatch(color));
    }
    return pItem;
}
} // namespace

// static
void DlgLinkedTracks::showForTrack(QWidget* pParent,
        Library* pLibrary,
        TrackId trackId,
        DbId groupId) {
    static QPointer<DlgLinkedTracks> s_pDialog;
    if (s_pDialog) {
        s_pDialog->close();
    }
    s_pDialog = new DlgLinkedTracks(pParent, pLibrary, trackId, groupId);
    s_pDialog->show();
}

DlgLinkedTracks::DlgLinkedTracks(QWidget* pParent,
        Library* pLibrary,
        TrackId trackId,
        DbId groupId)
        : QDialog(pParent),
          m_pLibrary(pLibrary),
          m_pTableLinkedTracks(new QTableWidget(this)),
          m_pComboBoxLinkedTracksType(new QComboBox(this)),
          m_pComboBoxLinkedTracksGroup(new QComboBox(this)) {
    setAttribute(Qt::WA_DeleteOnClose);

    RelationsDao& relationsDao = m_pLibrary->trackCollectionManager()
                                         ->internalCollection()
                                         ->getRelationsDAO();

    TrackPointer pTrack = m_pLibrary->trackCollectionManager()->getTrackById(trackId);
    setWindowTitle(pTrack
                    ? tr("Linked Tracks: %1 - %2").arg(pTrack->getArtist(), pTrack->getTitle())
                    : tr("Linked Tracks"));

    m_pComboBoxLinkedTracksGroup->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_pComboBoxLinkedTracksGroup->setMinimumContentsLength(30);

    auto* pLayout = new QVBoxLayout(this);
    auto* pSelectorLayout = new QHBoxLayout();
    pSelectorLayout->addWidget(new QLabel(tr("Relation type:"), this));
    pSelectorLayout->addWidget(m_pComboBoxLinkedTracksType);
    pSelectorLayout->addWidget(new QLabel(tr("Group:"), this));
    pSelectorLayout->addWidget(m_pComboBoxLinkedTracksGroup);
    pSelectorLayout->addStretch();
    pLayout->addLayout(pSelectorLayout);
    pLayout->addWidget(m_pTableLinkedTracks);
    pLayout->addWidget(new QLabel(
            tr("Click a track to select it in the library. "
               "Click a column header to sort."),
            this));

    m_pTableLinkedTracks->setColumnCount(kColumnCount);
    m_pTableLinkedTracks->setHorizontalHeaderLabels({tr("Type"),
            tr("Group"),
            tr("Group Comment"),
            tr("Artist"),
            tr("Title"),
            tr("Album"),
            tr("FileType"),
            tr("Year"),
            tr("BPM"),
            tr("Key"),
            tr("Comment")});
    m_pTableLinkedTracks->verticalHeader()->setVisible(false);
    m_pTableLinkedTracks->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pTableLinkedTracks->setSelectionMode(QAbstractItemView::SingleSelection);
    m_pTableLinkedTracks->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pTableLinkedTracks->horizontalHeader()->setStretchLastSection(true);

    const QList<RelationsDao::TrackRelationRow> rows =
            relationsDao.relationsForTrack(trackId);
    m_pTableLinkedTracks->setRowCount(rows.size());
    for (int row = 0; row < rows.size(); ++row) {
        const RelationsDao::TrackRelationRow& relationRow = rows.at(row);

        auto* pTypeItem = new RelationSortItem(relationRow.relationType, false);
        // The linked track and the group of this row
        pTypeItem->setData(kRoleLinkedTrackId, relationRow.linkedTrackId.toVariant());
        pTypeItem->setData(kRoleGroupId, relationRow.groupId.toVariant());
        m_pTableLinkedTracks->setItem(row, kColumnRelationType, pTypeItem);

        auto* pGroupItem = new QTableWidgetItem();
        pGroupItem->setData(Qt::DisplayRole, relationRow.groupId.toVariant());
        m_pTableLinkedTracks->setItem(row, kColumnGroup, pGroupItem);

        m_pTableLinkedTracks->setItem(row,
                kColumnGroupComment,
                new RelationSortItem(
                        relationformat::expandComment(relationRow.groupComment),
                        true));
        m_pTableLinkedTracks->setItem(row,
                kColumnArtist,
                new RelationSortItem(relationRow.artist, false));
        m_pTableLinkedTracks->setItem(row,
                kColumnTitle,
                new RelationSortItem(relationRow.title, false));
        m_pTableLinkedTracks->setItem(row,
                kColumnAlbum,
                new RelationSortItem(relationRow.album, false));
        m_pTableLinkedTracks->setItem(row,
                kColumnFileType,
                new RelationSortItem(relationRow.filetype, false));
        m_pTableLinkedTracks->setItem(row,
                kColumnBPM,
                makeBpmItem(relationRow));
        m_pTableLinkedTracks->setItem(row,
                kColumnKey,
                makeKeyItem(relationRow));
        m_pTableLinkedTracks->setItem(row,
                kColumnYear,
                new RelationSortItem(relationRow.year.trimmed().left(4), true));
        m_pTableLinkedTracks->setItem(row,
                kColumnComment,
                new RelationSortItem(relationformat::expandComment(
                                             relationRow.groupTrackComment),
                        true));
    }
    m_pTableLinkedTracks->resizeColumnsToContents();

    // Initial order: type, then the order of the query (group, artist, title)
    m_pTableLinkedTracks->horizontalHeader()->setSortIndicator(
            kColumnRelationType, Qt::AscendingOrder);
    m_pTableLinkedTracks->setSortingEnabled(true);

    // Type selector: show only the linked tracks of one relation type
    QMap<QString, int> trackCountByType;
    for (const RelationsDao::TrackRelationRow& typeRow : rows) {
        ++trackCountByType[typeRow.relationType];
    }
    m_pComboBoxLinkedTracksType->addItem(tr("All types (%1)").arg(rows.size()), QString());
    // for (auto it = trackCountByType.constBegin(); it != trackCountByType.constEnd(); ++it) {
    //     m_pComboBoxLinkedTracksType->addItem(
    //             QStringLiteral("%1 (%2)").arg(it.key()).arg(it.value()), it.key());
    // }
    //   The types in alphabetical order, ignoring case (CMRT, Color, Composer, COVER)
    QStringList sortedTypes = trackCountByType.keys();
    std::sort(sortedTypes.begin(),
            sortedTypes.end(),
            [](const QString& a, const QString& b) {
                return a.compare(b, Qt::CaseInsensitive) < 0;
            });
    for (const QString& type : std::as_const(sortedTypes)) {
        m_pComboBoxLinkedTracksType->addItem(
                QStringLiteral("%1 (%2)")
                        .arg(type, QString::number(trackCountByType.value(type))),
                type);
    }

    // Opened for one group (from the menu): choose the type and the group of
    // that group. Without a group all relations are shown.
    QString selectedType;
    if (groupId.isValid()) {
        for (const RelationsDao::TrackRelationRow& groupRow : rows) {
            if (groupRow.groupId == groupId) {
                selectedType = groupRow.relationType;
                break;
            }
        }
    }
    const int typeIndex = selectedType.isEmpty()
            ? 0
            : std::max(0, m_pComboBoxLinkedTracksType->findData(selectedType));
    m_pComboBoxLinkedTracksType->setCurrentIndex(typeIndex);
    fillGroupSelector(selectedType.isEmpty() ? QString() : selectedType,
            (groupId.isValid() && !selectedType.isEmpty()) ? groupId.toVariant() : QVariant());
    applyFilter();

    connect(m_pComboBoxLinkedTracksType,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            [this](int) {
                fillGroupSelector(m_pComboBoxLinkedTracksType->currentData().toString(),
                        QVariant());
                applyFilter();
            });
    connect(m_pComboBoxLinkedTracksGroup,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            [this](int) {
                applyFilter();
            });

    connect(m_pTableLinkedTracks, &QTableWidget::cellClicked, this, [this](int row, int) {
        QTableWidgetItem* pItem = m_pTableLinkedTracks->item(row, kColumnRelationType);
        if (pItem) {
            selectInLibrary(TrackId(pItem->data(kRoleLinkedTrackId)));
        }
    });

    if (s_lastGeometry.isEmpty()) {
        resize(900, 500);
    } else {
        restoreGeometry(s_lastGeometry);
    }
}

void DlgLinkedTracks::fillGroupSelector(const QString& type, const QVariant& selectedGroupId) {
    // The groups of the chosen type (all groups when no type is chosen), with
    // the number of tracks of every group
    QStringList groupOrder;
    QHash<QString, int> countByGroup;
    QHash<QString, QString> labelByGroup;
    QHash<QString, QVariant> idByGroup;
    for (int row = 0; row < m_pTableLinkedTracks->rowCount(); ++row) {
        const QTableWidgetItem* pTypeItem = m_pTableLinkedTracks->item(row, kColumnRelationType);
        if (!pTypeItem) {
            continue;
        }
        const QString rowType = pTypeItem->text();
        if (!type.isEmpty() && rowType != type) {
            continue;
        }
        const QVariant groupId = pTypeItem->data(kRoleGroupId);
        const QString groupKey = groupId.toString();
        if (!countByGroup.contains(groupKey)) {
            const QTableWidgetItem* pCommentItem =
                    m_pTableLinkedTracks->item(row, kColumnGroupComment);
            QString label = pCommentItem ? pCommentItem->text() : QString();
            if (label.isEmpty()) {
                label = tr("Group %1").arg(groupKey);
            }
            // With all types the group is shown with its type
            if (type.isEmpty()) {
                label = rowType + QStringLiteral(": ") + label;
            }
            groupOrder.append(groupKey);
            labelByGroup.insert(groupKey, label);
            idByGroup.insert(groupKey, groupId);
        }
        ++countByGroup[groupKey];
    }

    int totalTracks = 0;
    for (const QString& groupKey : std::as_const(groupOrder)) {
        totalTracks += countByGroup.value(groupKey);
    }

    const QSignalBlocker blocker(m_pComboBoxLinkedTracksGroup);
    m_pComboBoxLinkedTracksGroup->clear();
    m_pComboBoxLinkedTracksGroup->addItem(tr("All groups (%1)").arg(totalTracks), QVariant());
    int selectedIndex = 0;
    for (const QString& groupKey : std::as_const(groupOrder)) {
        m_pComboBoxLinkedTracksGroup->addItem(
                QStringLiteral("%1 (%2)")
                        .arg(labelByGroup.value(groupKey),
                                QString::number(countByGroup.value(groupKey))),
                idByGroup.value(groupKey));
        if (selectedGroupId.isValid() && groupKey == selectedGroupId.toString()) {
            selectedIndex = m_pComboBoxLinkedTracksGroup->count() - 1;
        }
    }
    m_pComboBoxLinkedTracksGroup->setCurrentIndex(selectedIndex);
}

void DlgLinkedTracks::applyFilter() {
    const QString type = m_pComboBoxLinkedTracksType->currentData().toString();
    // Empty: all groups
    const QString groupKey = m_pComboBoxLinkedTracksGroup->currentData().toString();
    for (int row = 0; row < m_pTableLinkedTracks->rowCount(); ++row) {
        const QTableWidgetItem* pTypeItem = m_pTableLinkedTracks->item(row, kColumnRelationType);
        const bool hidden = pTypeItem &&
                ((!type.isEmpty() && pTypeItem->text() != type) ||
                        (!groupKey.isEmpty() &&
                                pTypeItem->data(kRoleGroupId).toString() != groupKey));
        m_pTableLinkedTracks->setRowHidden(row, hidden);
    }
}

void DlgLinkedTracks::done(int result) {
    s_lastGeometry = saveGeometry();
    QDialog::done(result);
}

void DlgLinkedTracks::selectInLibrary(TrackId trackId) {
    if (!trackId.isValid() || !m_pLibrary) {
        return;
    }
    // Show the Tracks view without a search filter, then select the track in it
    m_pLibrary->searchTracksInCollection(QString());
    QTimer::singleShot(0, m_pLibrary, [pLibrary = m_pLibrary, trackId]() {
        emit pLibrary->selectTrack(trackId);
    });
}
