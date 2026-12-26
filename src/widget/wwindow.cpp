#include "widget/wwindow.h"

#include <QApplication>
#include <QDebug>
#include <QDomNode>
#include <QEvent>
#include <QGuiApplication>
#include <QOpenGLContext>
#include <QScreen>
#include <QShortcut>
#include <QShowEvent>
#include <QTimer>
#include <QWindow>
#include <algorithm>
#include <utility>

#ifdef MIXXX_USE_QOPENGL
#include <QGuiApplication>

#include "widget/tooltipqopengl.h"
#include "widget/winitialglwidget.h"
#endif

#include "moc_wwindow.cpp"
#include "skin/legacy/skincontext.h"

namespace {
const QString kConfigGroup = QStringLiteral("[Interface]");
// Name of the screen for the skin windows (see the Interface preferences).
// Empty: automatic.
const QString kScreenItem = QStringLiteral("secondary_window_screen");

// Temporary probe: which windows exist, and how OpenGL contexts are shared
// void dumpWindows(const char* when) {
//    qWarning() << "=== windows" << when
//               << "AA_ShareOpenGLContexts"
//               << QCoreApplication::testAttribute(Qt::AA_ShareOpenGLContexts)
//               << "globalShareContext" << QOpenGLContext::globalShareContext();
//    const QList<QWidget*> widgets = QApplication::topLevelWidgets();
//    for (const QWidget* pWidget : widgets) {
//        qWarning() << "  QWidget" << pWidget->metaObject()->className()
//                   << "name" << pWidget->objectName()
//                   << "title" << pWidget->windowTitle()
//                   << "geometry" << pWidget->geometry()
//                   << "visible" << pWidget->isVisible();
//    }
//    const QList<QWindow*> windows = QGuiApplication::topLevelWindows();
//    for (const QWindow* pWindow : windows) {
//        qWarning() << "  QWindow" << pWindow->metaObject()->className()
//                   << "title" << pWindow->title()
//                   << "geometry" << pWindow->geometry()
//                   << "visible" << pWindow->isVisible()
//                   << "screen" << (pWindow->screen() ? pWindow->screen()->name() : QString());
//    }
//}
} // namespace

WWindow::WWindow(QWidget* pParent, UserSettingsPointer pConfig)
        : WWidgetGroup(pParent),
          m_pConfig(std::move(pConfig)),
          m_pContent(new WWidgetGroup(pParent)),
          m_bSkinFullscreen(false),
          m_bFullScreen(false) {
    // The placeholder takes no space in the layout of the skin
    setFixedSize(0, 0);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    // The window: a top-level window that has the skin as its (QWidget) parent,
    // so it gets the style of the skin and is deleted with it
    m_pContent->setWindowFlags(Qt::Window);
    m_pContent->setWindowTitle(tr("Mixxx"));
    m_pContent->setAttribute(Qt::WA_QuitOnClose, false);
    m_pContent->installEventFilter(this);

    // F11 in this window: only this window goes full screen (the main window
    // has its own F11)
    auto* pFullScreenShortcut = new QShortcut(QKeySequence(Qt::Key_F11), m_pContent);
    pFullScreenShortcut->setContext(Qt::WindowShortcut);
    connect(pFullScreenShortcut, &QShortcut::activated, this, &WWindow::toggleFullScreen);
}

void WWindow::setupWindow(const QDomNode& node, const SkinContext& context) {
    const QString title = context.selectString(node, QStringLiteral("Title"));
    if (!title.isEmpty()) {
        m_pContent->setWindowTitle(title);
    }
    m_bSkinFullscreen = context.selectBool(node, QStringLiteral("Fullscreen"), false);
    m_bFullScreen = m_bSkinFullscreen;
}

void WWindow::showEvent(QShowEvent* pEvent) {
    // The placeholder takes no space in the skin, whatever the <SizePolicy> of the
    // node says (the parser applies it to this widget after parseWindow())
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedSize(0, 0);
    WWidgetGroup::showEvent(pEvent);
    installMainWindowFilter();
    scheduleUpdate();
}

void WWindow::hideEvent(QHideEvent* pEvent) {
    WWidgetGroup::hideEvent(pEvent);
    scheduleUpdate();
}

void WWindow::toggleFullScreen() {
    m_bFullScreen = !m_pContent->isFullScreen();
    updateWindow();
}

void WWindow::scheduleUpdate() {
    // Several show/hide events can follow each other (page switches)
    QTimer::singleShot(0, this, &WWindow::updateWindow);
}

void WWindow::updateWindow() {
    if (!m_pContent) {
        return;
    }
    // The placeholder is visible when its page of the skin and the skin itself
    // are visible
    const bool shouldShow = isVisible();
    if (shouldShow && !m_pContent->isVisible()) {
        openWindow();
    } else if (!shouldShow && m_pContent->isVisible()) {
        closeWindow();
    } else if (shouldShow) {
        // Visible: follow the full screen state
        const bool wantsFull = wantsFullScreen();
        // if (wantsFull != m_pContent->isFullScreen()) {
        //     if (wantsFull) {
        //         openWindow();
        //     } else {
        //         m_pContent->showNormal();
        //     }
        // }
        if (wantsFull != m_pContent->isFullScreen()) {
            if (wantsFull) {
                // On the screen where the window is now
                m_pContent->showFullScreen();
            } else {
                m_pContent->showNormal();
            }
        }
    }
}

void WWindow::openWindow() {
    // dumpWindows("before open");
    QTimer::singleShot(1500, this, []() {
        //  dumpWindows("after open");
    });
    QScreen* pScreen = chooseScreen();

    // Create the native window now: the screen must be set before the window is
    // shown. On Wayland a window cannot be placed, but it can be made full screen
    // on a chosen output.
    m_pContent->winId();
    if (QWindow* pHandle = m_pContent->windowHandle()) {
        // No transient parent: some compositors keep such a window on the screen of
        // its parent
        pHandle->setTransientParent(nullptr);
        if (pScreen) {
            pHandle->setScreen(pScreen);
        }
    }

    if (wantsFullScreen() && pScreen) {
        m_pContent->setGeometry(pScreen->geometry());
        m_pContent->showFullScreen();
        return;
    }

    const QString saved = m_pConfig->getValueString(geometryKey());
    const bool restored = !saved.isEmpty() &&
            m_pContent->restoreGeometry(QByteArray::fromBase64(saved.toLatin1()));
    if (!restored && pScreen) {
        const QRect available = pScreen->availableGeometry();
        m_pContent->resize(std::min(1280, available.width() - 80),
                std::min(420, available.height() - 80));
        m_pContent->move(available.topLeft() + QPoint(40, 40));
    }
    m_pContent->show();
}

void WWindow::closeWindow() {
    saveWindowGeometry();
    m_pContent->hide();
}

void WWindow::saveWindowGeometry() {
    if (m_pContent && m_pContent->isVisible() && !m_pContent->isFullScreen()) {
        m_pConfig->set(geometryKey(),
                ConfigValue(QString::fromLatin1(m_pContent->saveGeometry().toBase64())));
    }
}

ConfigKey WWindow::geometryKey() const {
    const QString name = objectName().isEmpty() ? QStringLiteral("window") : objectName();
    return ConfigKey(kConfigGroup, name + QStringLiteral("_geometry"));
}

void WWindow::installMainWindowFilter() {
    QWidget* pMain = window();
    if (!pMain || pMain == m_pMainWindow) {
        return;
    }
    if (m_pMainWindow) {
        m_pMainWindow->removeEventFilter(this);
    }
    m_pMainWindow = pMain;
    m_pMainWindow->installEventFilter(this);
}

bool WWindow::wantsFullScreen() const {
    // return m_bSkinFullscreen || (m_pMainWindow && m_pMainWindow->isFullScreen());
    return m_bFullScreen;
}

QScreen* WWindow::chooseScreen() const {
    const QList<QScreen*> screens = QGuiApplication::screens();
    const QString wanted = m_pConfig->getValueString(ConfigKey(kConfigGroup, kScreenItem));
    if (!wanted.isEmpty()) {
        for (QScreen* pScreen : screens) {
            if (pScreen->name() == wanted) {
                return pScreen;
            }
        }
    }
    // Automatic: another screen than the one of the main window, the widest one
    // first (eg a 2160x720 display for the waveforms)
    QScreen* pMainScreen = m_pMainWindow ? m_pMainWindow->screen()
                                         : QGuiApplication::primaryScreen();
    QScreen* pBest = nullptr;
    double bestRatio = 0.0;
    for (QScreen* pScreen : screens) {
        if (pScreen == pMainScreen) {
            continue;
        }
        const QRect geometry = pScreen->geometry();
        const double ratio = static_cast<double>(geometry.width()) / std::max(1, geometry.height());
        if (!pBest || ratio > bestRatio) {
            pBest = pScreen;
            bestRatio = ratio;
        }
    }
    return pBest ? pBest : pMainScreen;
}

bool WWindow::eventFilter(QObject* pWatched, QEvent* pEvent) {
    // if (pWatched == m_pMainWindow && pEvent->type() == QEvent::WindowStateChange) {
    //     // F11 of the main window: the window follows
    //     scheduleUpdate();
    // } else if (pWatched == m_pContent && pEvent->type() == QEvent::Close) {
    if (pWatched == m_pContent && pEvent->type() == QEvent::Close) {
        saveWindowGeometry();
    }
    return WWidgetGroup::eventFilter(pWatched, pEvent);
}
