#include "widget/glwidgetrestart.h"

#include <QCoreApplication>
#include <QDebug>
#include <QList>
#include <QTimer>
#include <QWidget>
#include <memory>

#include "control/controlproxy.h"
#include "preferences/configobject.h"
#include "widget/wspinnybase.h"
#include "widget/wvumeterbase.h"

namespace glwidgetrestart {

namespace {
bool s_cyclePending = false;
} // namespace

void cycleSkinVisibility(int hideAfterMs, int showAfterMs) {
    if (s_cyclePending) {
        return;
    }
    s_cyclePending = true;
    // The application is the context of the timers: they run even when the
    // window is deleted meanwhile, so the controls are always switched on again
    QObject* pContext = QCoreApplication::instance();
    QTimer::singleShot(hideAfterMs, pContext, [showAfterMs, pContext]() {
        // The skin settings that show the mixer and the spinnies
        const QList<ConfigKey> keys = {
                ConfigKey(QStringLiteral("[Skin]"), QStringLiteral("show_mixer")),
                ConfigKey(QStringLiteral("[Skin]"), QStringLiteral("show_spinnies"))};
        const auto hidden = std::make_shared<QList<ConfigKey>>();
        for (const ConfigKey& key : keys) {
            ControlProxy proxy(key, nullptr, ControlFlag::AllowInvalidKey);
            if (proxy.valid() && proxy.get() > 0.0) {
                proxy.set(0.0);
                hidden->append(key);
            }
        }
        if (hidden->isEmpty()) {
            s_cyclePending = false;
            return;
        }
        qWarning() << "glwidgetrestart: skin settings off for a moment" << hidden->size();
        QTimer::singleShot(showAfterMs, pContext, [hidden]() {
            for (const ConfigKey& key : std::as_const(*hidden)) {
                ControlProxy proxy(key, nullptr, ControlFlag::AllowInvalidKey);
                proxy.set(1.0);
            }
            s_cyclePending = false;
        });
    });
}

void refreshGlWidgets(QWidget* pRoot) {
    qDebug() << "[refreshGlWidgets] called";
    if (!pRoot) {
        return;
    }
    int vuMeterCount = 0;
    const QList<WVuMeterBase*> vuMeters = pRoot->findChildren<WVuMeterBase*>();
    for (WVuMeterBase* pMeter : vuMeters) {
        if (pMeter->isVisible()) {
            // pMeter->refreshOpenGLWindow();
            // pMeter->forceRender();
            //++vuMeterCount;
            pMeter->refreshOpenGLWindow();
            pMeter->forceRender();
            // After the native window was shown again
            QTimer::singleShot(500, pMeter, [pMeter]() {
                pMeter->forceRender();
            });
            ++vuMeterCount;
        }
    }
    int spinnyCount = 0;
    const QList<WSpinnyBase*> spinnies = pRoot->findChildren<WSpinnyBase*>();
    for (WSpinnyBase* pSpinny : spinnies) {
        if (pSpinny->isVisible()) {
            pSpinny->refreshOpenGLWindow();
            ++spinnyCount;
        }
    }
    qWarning() << "glwidgetrestart: refreshed" << vuMeterCount << "VU meters and"
               << spinnyCount << "spinnies";
}

void refreshGlWidgetsLater(QWidget* pRoot, int delayMs) {
    if (!pRoot) {
        return;
    }
    // pRoot is the context: nothing happens when it is deleted meanwhile
    QTimer::singleShot(delayMs, pRoot, [pRoot]() {
        refreshGlWidgets(pRoot);
    });
}

} // namespace glwidgetrestart
