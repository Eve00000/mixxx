#pragma once

#include <QList>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include "preferences/configobject.h"

class QDomNode;
class SkinContext;

// Skin element <SizeWatcher>: a widget without size that watches the group it
// is in. It measures the height of one waveform in that group and sets a
// control to a level, so the skin can show bigger controls (stem and beatgrid
// controls) for a big waveform:
//
//   <SizeWatcher>
//     <ConfigKey>[Skin],waveform_controls_large</ConfigKey>
//     <MinHeight>200,240</MinHeight>    heights of one waveform where level 1,
//     2, ...
//                                       starts, default 300 (levels 0 and 1)
//     <Hysteresis>20</Hysteresis>       back to the lower level below MinHeight
//     minus this,
//                                       default 40 (at most half the smallest
//                                       gap)
//     <Rows>2</Rows>                    waveforms in the group, used when no
//     waveform is visible <Property>waveformLarge</Property>      optional: QSS
//     property of the group,
//                                             "true" from level 1, "false" at
//                                             level 0
//     <LevelProperty>waveformLevel</LevelProperty>  optional: QSS property with
//     the level number <RepolishChildren>false</RepolishChildren>    default
//     true: apply the style of all widgets in
//                                                   the group again when a
//                                                   property changes. Only
//                                                   needed when QSS selectors
//                                                   on the properties are used.
//   </SizeWatcher>
//
// The control must exist in the skin (<attribute> in the manifest). A
// WidgetStack with currentpage on this control picks the page of the level.
class WSizeWatcher : public QWidget {
    Q_OBJECT
  public:
    explicit WSizeWatcher(QWidget* pParent);

    void setup(const QDomNode& node, const SkinContext& context);

  protected:
    void showEvent(QShowEvent* pEvent) override;
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;

  private:
    void evaluate();
    void setLevel(int level);
    void logBlockers(int height) const;
    void releaseMinimumHeight();

    ConfigKey m_levelKey;
    // The heights where a level starts, ascending
    QList<int> m_minHeights;
    int m_hysteresis;
    int m_rows;
    QString m_property;
    QString m_levelProperty;
    int m_level;
    int m_loggedBlockersLevel = -1;
    bool m_bMinimumReleased = false;
    QStringList m_releaseNames;
    bool m_repolishChildren;
    QTimer m_evaluateTimer;
    QPointer<QWidget> m_pWatched;
};
