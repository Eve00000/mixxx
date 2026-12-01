#pragma once

#include <QDialog>
#include <QVariant>

#include "track/trackid.h"
#include "util/db/dbid.h"

class Library;
class QComboBox;
class QTableWidget;

class DlgLinkedTracks : public QDialog {
    Q_OBJECT
  public:
    // Shows the linked tracks window of a track. Only one window is open at a
    // time: an open window is replaced. With a group id the window opens with
    // the type and the group of that group chosen, without it all relations of
    // the track are shown.
    static void showForTrack(QWidget* pParent,
            Library* pLibrary,
            TrackId trackId,
            DbId groupId = DbId());

    void done(int result) override;

  private:
    DlgLinkedTracks(QWidget* pParent, Library* pLibrary, TrackId trackId, DbId groupId);

    void selectInLibrary(TrackId trackId);
    // Fills the group selector with the groups of the chosen type (all groups
    // when no type is chosen)
    void fillGroupSelector(const QString& type, const QVariant& selectedGroupId);
    // Shows only the rows of the chosen type and group
    void applyFilter();

    Library* m_pLibrary;
    QTableWidget* m_pTableLinkedTracks;
    QComboBox* m_pComboBoxLinkedTracksType;
    QComboBox* m_pComboBoxLinkedTracksGroup;
};
