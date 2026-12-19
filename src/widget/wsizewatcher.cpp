#include "widget/wsizewatcher.h"

#include <QDebug>
#include <QDomNode>
#include <QEvent>
#include <QSet>
#include <QStringList>
#include <QStyle>
#include <algorithm>

#include "control/pollingcontrolproxy.h"
#include "moc_wsizewatcher.cpp"
#include "skin/legacy/skincontext.h"
#include "widget/wwaveformviewer.h"

namespace {
constexpr int kDefaultMinHeight = 300;
constexpr int kDefaultHysteresis = 40;
constexpr int kDefaultRows = 2;
} // namespace

WSizeWatcher::WSizeWatcher(QWidget* pParent)
        : QWidget(pParent),
          m_minHeights({kDefaultMinHeight}),
          m_hysteresis(kDefaultHysteresis),
          m_rows(kDefaultRows),
          m_level(0),
          m_repolishChildren(true) {
    // Takes no space in the layout of the skin
    setFixedSize(0, 0);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_evaluateTimer.setSingleShot(true);
    m_evaluateTimer.setInterval(50);
    connect(&m_evaluateTimer, &QTimer::timeout, this, &WSizeWatcher::evaluate);
}

void WSizeWatcher::setup(const QDomNode& node, const SkinContext& context) {
    const QString key = context.selectString(node, QStringLiteral("ConfigKey"));
    if (!key.isEmpty()) {
        m_levelKey = ConfigKey::parseCommaSeparated(key);
    }

    // MinHeight: one height, or a list: 200,240
    const QStringList heights =
            context.selectString(node, QStringLiteral("MinHeight"))
                    .split(QLatin1Char(','), Qt::SkipEmptyParts);
    QList<int> minHeights;
    for (const QString& height : heights) {
        bool ok = false;
        const int value = height.trimmed().toInt(&ok);
        if (ok && value > 0) {
            minHeights.append(value);
        }
    }
    if (!minHeights.isEmpty()) {
        std::sort(minHeights.begin(), minHeights.end());
        m_minHeights = minHeights;
    }

    const int hysteresis = context.selectInt(node, QStringLiteral("Hysteresis"));
    if (hysteresis > 0) {
        m_hysteresis = hysteresis;
    } else {
        // Not wider than half of the smallest gap between two levels
        int smallestGap = kDefaultHysteresis * 2;
        for (int i = 1; i < m_minHeights.size(); ++i) {
            smallestGap = std::min(smallestGap, m_minHeights.at(i) - m_minHeights.at(i - 1));
        }
        m_hysteresis = std::min(kDefaultHysteresis, smallestGap / 2);
    }

    const int rows = context.selectInt(node, QStringLiteral("Rows"));
    if (rows > 0) {
        m_rows = rows;
    }
    m_property = context.selectString(node, QStringLiteral("Property"));
    m_releaseNames = context.selectString(node, QStringLiteral("ReleaseMinimumOf"))
                             .split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (QString& name : m_releaseNames) {
        name = name.trimmed();
    }
    m_levelProperty = context.selectString(node, QStringLiteral("LevelProperty"));
    m_repolishChildren = context.selectBool(node, QStringLiteral("RepolishChildren"), true);
}

void WSizeWatcher::showEvent(QShowEvent* pEvent) {
    QWidget::showEvent(pEvent);
    QWidget* pParent = parentWidget();
    if (pParent && pParent != m_pWatched) {
        if (m_pWatched) {
            m_pWatched->removeEventFilter(this);
        }
        m_pWatched = pParent;
        m_pWatched->installEventFilter(this);
    }
    releaseMinimumHeight();
    m_evaluateTimer.start();
}

bool WSizeWatcher::eventFilter(QObject* pWatched, QEvent* pEvent) {
    if (pWatched == m_pWatched &&
            (pEvent->type() == QEvent::Resize || pEvent->type() == QEvent::Show ||
                    pEvent->type() == QEvent::LayoutRequest)) {
        // The layout gives the children their size after this event: measure then
        m_evaluateTimer.start();
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

void WSizeWatcher::evaluate() {
    if (!m_pWatched || !m_pWatched->isVisible()) {
        return;
    }
    // The height of one waveform: the tallest visible waveform in the group.
    // Without waveforms: the height of the group divided by the number of rows.
    int height = 0;
    const QList<WWaveformViewer*> viewers = m_pWatched->findChildren<WWaveformViewer*>();
    for (const WWaveformViewer* pViewer : viewers) {
        if (pViewer->isVisible()) {
            height = std::max(height, pViewer->height());
        }
    }
    if (height == 0) {
        height = m_pWatched->height() / std::max(1, m_rows);
    }
    if (height <= 0) {
        return;
    }

    // The level is the number of heights that are reached. Hysteresis: dragging a
    // splitter must not make the controls flip back and forth.
    const int levelCount = static_cast<int>(m_minHeights.size());
    int level = m_level;
    while (level < levelCount && height >= m_minHeights.at(level)) {
        ++level;
    }
    while (level > 0 && height < m_minHeights.at(level - 1) - m_hysteresis) {
        --level;
    }
    if (level != m_level) {
        qDebug() << "WSizeWatcher: waveform height" << height << "level" << level;
        setLevel(level);
    } else if (level > 0 && level != m_loggedBlockersLevel &&
            height < m_minHeights.at(level - 1) + 40) {
        // The height stays close to the start of this level: something may keep
        // the group from getting smaller
        m_loggedBlockersLevel = level;
        logBlockers(height);
    }
}

void WSizeWatcher::releaseMinimumHeight() {
    if (m_bMinimumReleased || m_releaseNames.isEmpty() || !m_pWatched) {
        return;
    }
    // The named widgets and all the widgets between them and the watched group
    // (they all pass on the minimum height of the controls)
    QSet<QWidget*> widgets;
    const QList<QWidget*> all = m_pWatched->findChildren<QWidget*>();
    for (QWidget* pWidget : all) {
        if (!m_releaseNames.contains(pWidget->objectName())) {
            continue;
        }
        for (QWidget* pChain = pWidget; pChain && pChain != m_pWatched;
                pChain = pChain->parentWidget()) {
            widgets.insert(pChain);
        }
    }
    for (QWidget* pWidget : std::as_const(widgets)) {
        QSizePolicy policy = pWidget->sizePolicy();
        policy.setVerticalPolicy(QSizePolicy::Ignored);
        pWidget->setSizePolicy(policy);
        if (pWidget->minimumHeight() > 0) {
            qDebug() << "WSizeWatcher: explicit minimum height stays"
                     << pWidget->metaObject()->className() << pWidget->objectName()
                     << pWidget->minimumHeight();
        }
        pWidget->updateGeometry();
    }
    m_bMinimumReleased = !widgets.isEmpty();
    qDebug() << "WSizeWatcher: minimum height released for" << widgets.size() << "widgets";
}

void WSizeWatcher::logBlockers(int height) const {
    if (!m_pWatched || m_level <= 0) {
        return;
    }
    // The widgets that need more height than the level is left at
    const int limit = m_minHeights.at(m_level - 1) - m_hysteresis;
    qDebug() << "WSizeWatcher: level" << m_level << "height" << height
             << "is left below" << limit << "- widgets that need more height:";
    const QList<QWidget*> widgets = m_pWatched->findChildren<QWidget*>();
    for (const QWidget* pWidget : widgets) {
        if (!pWidget->isVisible()) {
            continue;
        }
        const int minHeight = std::max(pWidget->minimumSizeHint().height(),
                pWidget->minimumHeight());
        if (minHeight >= limit) {
            qDebug() << "   " << pWidget->metaObject()->className() << pWidget->objectName()
                     << "min height" << minHeight
                     << "explicit min" << pWidget->minimumHeight()
                     << "vertical policy" << pWidget->sizePolicy().verticalPolicy();
        }
    }
}

void WSizeWatcher::setLevel(int level) {
    m_level = level;
    if (!m_levelKey.group.isEmpty()) {
        PollingControlProxy proxy(
                m_levelKey.group, m_levelKey.item, ControlFlag::AllowMissingOrInvalid);
        proxy.set(static_cast<double>(level));
    }
    if (!m_pWatched || (m_property.isEmpty() && m_levelProperty.isEmpty())) {
        return;
    }
    // QSS: #WaveformContainer[waveformLarge="true"] QLabel { ... }
    //      #WaveformContainer[waveformLevel="2"] QLabel { ... }
    if (!m_property.isEmpty()) {
        m_pWatched->setProperty(m_property.toUtf8().constData(),
                level > 0 ? QStringLiteral("true") : QStringLiteral("false"));
    }
    if (!m_levelProperty.isEmpty()) {
        m_pWatched->setProperty(m_levelProperty.toUtf8().constData(), QString::number(level));
    }
    // The selectors of a property are only evaluated again after a new polish
    QStyle* pStyle = m_pWatched->style();
    pStyle->unpolish(m_pWatched);
    pStyle->polish(m_pWatched);

    if (!m_repolishChildren) {
        return;
    }
    const QList<QWidget*> children = m_pWatched->findChildren<QWidget*>();
    for (QWidget* pChild : children) {
        pStyle->unpolish(pChild);
        pStyle->polish(pChild);
    }
}
