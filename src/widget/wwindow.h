#pragma once

#include <QPointer>

#include "preferences/usersettings.h"
#include "widget/wwidgetgroup.h"

class QDomNode;
class QScreen;
class SkinContext;

// A skin <Window>: its children are shown in a separate top-level window instead
// of in the skin. The WWindow itself is an invisible placeholder without size in
// the layout of the skin. The window is only visible while the placeholder is
// visible, so it follows the page of the skin it is in and the visible control of
// the node, and it is only shown after the skin is completely loaded.
//
// The window goes full screen on its own screen when the main window goes full
// screen (F11) or when the node has <Fullscreen>true</Fullscreen>.
class WWindow : public WWidgetGroup {
    Q_OBJECT
  public:
    WWindow(QWidget* pParent, UserSettingsPointer pConfig);
    ~WWindow() override = default;

    // The widget that is the window: the children of the node are added to it
    WWidgetGroup* content() const {
        return m_pContent;
    }

    // Reads <Title> and <Fullscreen>
    void setupWindow(const QDomNode& node, const SkinContext& context);

    // Remembers the place and size of the window (also used before a skin reload)
    void saveWindowGeometry();

  protected:
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;

  private:
    void scheduleUpdate();
    void updateWindow();
    void openWindow();
    void closeWindow();
    void installMainWindowFilter();
    bool wantsFullScreen() const;
    void toggleFullScreen();
    QScreen* chooseScreen() const;
    ConfigKey geometryKey() const;

    UserSettingsPointer m_pConfig;
    QPointer<WWidgetGroup> m_pContent;
    QPointer<QWidget> m_pMainWindow;
    bool m_bSkinFullscreen;
    bool m_bFullScreen;
};
