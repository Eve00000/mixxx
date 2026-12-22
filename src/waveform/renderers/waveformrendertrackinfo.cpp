#include "waveform/renderers/waveformrendertrackinfo.h"

#include <QDebug>
#include <QPainter>
#include <QSizeF>
#include <QTime>
#include <algorithm>
#include <cmath>

#include "control/controlproxy.h"
#include "control/pollingcontrolproxy.h"
#include "skin/legacy/skincontext.h"
#include "track/track.h"
#include "util/painterscope.h"
#include "waveform/renderers/waveformwidgetrenderer.h"

namespace {
constexpr bool showDebugWaveformRenderTrackInfo = false;
constexpr double kPlayPositionEpsilon = 0.001;
constexpr double kRateEpsilon = 0.001;
} // namespace

WaveformRenderTrackInfo::WaveformRenderTrackInfo(WaveformWidgetRenderer* renderer)
        : WaveformRendererAbstract(renderer),
          m_pPlayPositionCO(nullptr),
          m_pRateRatioCO(nullptr),
          m_pDurationCO(nullptr),
          m_proxyShowTrackInfo(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyShowDeckNr(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_decknr"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyShowTitle(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_title"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyShowArtist(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_artist"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyShowTimeElapsed(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_time_elapsed"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyShowTimeRemaining(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_time_remaining"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyHorizontalAlign(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_horizontal_align"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyVerticalAlign(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_vertical_align"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyTextPointSize(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_textpointsize"),
                  ControlFlag::AllowMissingOrInvalid),
          m_proxyTextHeightLimit(QStringLiteral("[Waveform]"),
                  QStringLiteral("show_track_info_textheightlimit"),
                  ControlFlag::AllowMissingOrInvalid),
          m_showTrackInfo(true),
          m_showTrackInfoDeckNr(true),
          m_showTrackInfoTitle(true),
          m_showTrackInfoArtist(true),
          m_showTrackInfoTimeElapsed(true),
          m_showTrackInfoTimeRemaining(true),
          m_showTrackInfoHorizontalAlign(2), // default bottom
          m_showTrackInfoVerticalAlign(0),   // default left of waveform
          m_showTrackInfoTextPointSize(24),
          m_showTrackInfoTextHeightLimit(0),
          m_title(),
          m_artist(),
          m_deckNr(),
          m_currentPlayPosition(0.0),
          m_currentRateRatio(1.0),
          m_trackLengthSeconds(0.0),
          m_visible(true),
          m_lastTrackId(-1),
          m_style(),
          m_previousRendererSize(0, 0) {
    getPollingProxiesValues();
}

void WaveformRenderTrackInfo::setup(const QDomNode& node, const SkinContext& skinContext) {
    QString textColorStr = skinContext.selectString(node, QStringLiteral("TrackInfoTextColor"));
    if (!textColorStr.isEmpty()) {
        m_style.textColor = QColor(textColorStr);
    }

    QString fontOpacityStr = skinContext.selectString(node, QStringLiteral("TrackInfoFontOpacity"));
    if (!fontOpacityStr.isEmpty()) {
        m_style.fontOpacity = fontOpacityStr.toInt();
    }
    m_style.textColor.setAlpha(m_style.fontOpacity);

    QString bgColorStr = skinContext.selectString(node, QStringLiteral("TrackInfoBackgroundColor"));
    if (!bgColorStr.isEmpty()) {
        m_style.backgroundColor = QColor(bgColorStr);
        m_style.showBackground = true;
    }

    QString bgOpacityStr = skinContext.selectString(
            node, QStringLiteral("TrackInfoBackgroundOpacity"));
    if (!bgOpacityStr.isEmpty()) {
        m_style.backgroundOpacity = bgOpacityStr.toInt();
    }
    m_style.backgroundColor.setAlpha(m_style.backgroundOpacity);

    QString paddingStr = skinContext.selectString(node, QStringLiteral("TrackInfoPadding"));
    if (!paddingStr.isEmpty()) {
        m_style.padding = paddingStr.toInt();
    }

    QString marginStr = skinContext.selectString(node, QStringLiteral("TrackInfoMargin"));
    if (!marginStr.isEmpty()) {
        m_style.margin = marginStr.toInt();
    }
}

void WaveformRenderTrackInfo::getPollingProxiesValues() {
    m_showTrackInfo = m_proxyShowTrackInfo.get() > 0;
    m_showTrackInfoDeckNr = m_proxyShowDeckNr.get() > 0;
    m_showTrackInfoTitle = m_proxyShowTitle.get() > 0;
    m_showTrackInfoArtist = m_proxyShowArtist.get() > 0;
    m_showTrackInfoTimeElapsed = m_proxyShowTimeElapsed.get() > 0;
    m_showTrackInfoTimeRemaining = m_proxyShowTimeRemaining.get() > 0;
    m_showTrackInfoHorizontalAlign = static_cast<int>(m_proxyHorizontalAlign.get());
    m_showTrackInfoVerticalAlign = static_cast<int>(m_proxyVerticalAlign.get());
    m_showTrackInfoTextPointSize = static_cast<int>(m_proxyTextPointSize.get());
    m_showTrackInfoTextHeightLimit = static_cast<int>(m_proxyTextHeightLimit.get());

    if (showDebugWaveformRenderTrackInfo) {
        qDebug() << "[TrackInfo] -> "
                 << "show_track_info" << m_showTrackInfo
                 << "show_track_info_decknr" << m_showTrackInfoDeckNr
                 << "show_track_info_title" << m_showTrackInfoTitle
                 << "show_track_info_artist" << m_showTrackInfoArtist
                 << "show_track_info_time_elapsed" << m_showTrackInfoTimeElapsed
                 << "show_track_info_time_remaining" << m_showTrackInfoTimeRemaining
                 << "show_track_info_horizontal_align" << m_showTrackInfoHorizontalAlign
                 << "show_track_info_vertical_align" << m_showTrackInfoVerticalAlign
                 << "show_track_info_textpointsize" << m_showTrackInfoTextPointSize
                 << "show_track_info_textheightlimit" << m_showTrackInfoTextHeightLimit;
    }
}

void WaveformRenderTrackInfo::initPlayPositionControl() {
    if (!m_pWaveformRenderer || m_pWaveformRenderer->getGroup().isEmpty()) {
        return;
    }
    m_pPlayPositionCO = std::make_unique<ControlProxy>(
            m_pWaveformRenderer->getGroup(), QStringLiteral("playposition"));
    m_currentPlayPosition = m_pPlayPositionCO->get();
}

void WaveformRenderTrackInfo::initRateRatioControl() {
    if (!m_pWaveformRenderer || m_pWaveformRenderer->getGroup().isEmpty()) {
        return;
    }
    m_pRateRatioCO = std::make_unique<ControlProxy>(
            m_pWaveformRenderer->getGroup(), QStringLiteral("rate_ratio"));
    m_currentRateRatio = m_pRateRatioCO->get();
}

void WaveformRenderTrackInfo::initTrackControls() {
    if (!m_pWaveformRenderer || m_pWaveformRenderer->getGroup().isEmpty()) {
        return;
    }
    m_pDurationCO = std::make_unique<ControlProxy>(
            m_pWaveformRenderer->getGroup(), QStringLiteral("duration"));
}

void WaveformRenderTrackInfo::onSetTrack() {
    m_lastTrackId = -1;
    m_title.clear();
    m_artist.clear();
    m_currentPlayPosition = 0.0;
    m_trackLengthSeconds = 0.0;

    initPlayPositionControl();
    initRateRatioControl();
    initTrackControls();
    updateTrackMetadata();
}

void WaveformRenderTrackInfo::updateTrackMetadata() {
    TrackPointer pTrack = m_pWaveformRenderer->getTrackInfo();
    if (!pTrack) {
        m_title.clear();
        m_artist.clear();
        m_trackLengthSeconds = 0.0;
        return;
    }

    const int trackId = pTrack->getId().isValid()
            ? static_cast<int>(pTrack->getId().toVariant().toInt())
            : -1;
    const bool trackChanged = (trackId != m_lastTrackId);

    m_trackLengthSeconds = pTrack->getDuration();

    if (trackChanged || m_title.isEmpty()) {
        m_title = pTrack->getTitle();
        m_artist = pTrack->getArtist();
        m_lastTrackId = trackId;

        const QString group = m_pWaveformRenderer->getGroup();
        QString deckStr;
        for (QChar ch : group) {
            if (ch.isDigit()) {
                deckStr.append(ch);
            }
        }
        m_deckNr = deckStr;

        if (showDebugWaveformRenderTrackInfo) {
            qDebug() << "[WaveformRenderTrackInfo] metadata loaded - deck:" << m_deckNr
                     << "title:" << m_title
                     << "artist:" << m_artist
                     << "length:" << m_trackLengthSeconds;
        }
    }
}

QString WaveformRenderTrackInfo::formatTime(double seconds) const {
    if (seconds < 0.0 || !std::isfinite(seconds)) {
        return QStringLiteral("--:--");
    }
    const int total = static_cast<int>(std::floor(seconds));
    const int minutes = total / 60;
    const int secs = total % 60;
    return QStringLiteral("%1:%2")
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(secs, 2, 10, QLatin1Char('0'));
}

double WaveformRenderTrackInfo::elapsedSeconds() const {
    return std::clamp(m_currentPlayPosition, 0.0, 1.0) * m_trackLengthSeconds;
}

double WaveformRenderTrackInfo::remainingRealSeconds() const {
    const double remainingTrackTime =
            (1.0 - std::clamp(m_currentPlayPosition, 0.0, 1.0)) * m_trackLengthSeconds;
    // Guard against a stale/zero rate control on the very first frame.
    const double rate = (m_currentRateRatio > 0.0) ? m_currentRateRatio : 1.0;
    return remainingTrackTime / rate;
}

QString WaveformRenderTrackInfo::buildSingleLineText() const {
    // Format: <decknr> : <artist> - <title> [<time_elapsed>//<time_remaining>]
    QStringList parts;

    if (m_showTrackInfoDeckNr && !m_deckNr.isEmpty()) {
        parts << "Deck " + m_deckNr + QStringLiteral(" :");
    }
    if (m_showTrackInfoArtist && !m_artist.isEmpty()) {
        parts << m_artist;
    }
    if (m_showTrackInfoTitle && !m_title.isEmpty()) {
        if (!parts.isEmpty() && !parts.last().endsWith(QStringLiteral(":"))) {
            parts << QStringLiteral("-");
        }
        parts << m_title;
    }

    QString line = parts.join(QStringLiteral(" "));

    QStringList timeParts;
    if (m_showTrackInfoTimeElapsed) {
        timeParts << formatTime(elapsedSeconds());
    }
    if (m_showTrackInfoTimeRemaining) {
        timeParts << formatTime(remainingRealSeconds());
    }
    if (!timeParts.isEmpty()) {
        line += QStringLiteral(" [") + timeParts.join(QStringLiteral("//")) + QStringLiteral("]");
    }

    return line;
}

QStringList WaveformRenderTrackInfo::buildMultiLineText() const {
    QStringList lines;

    if (m_showTrackInfoDeckNr && !m_deckNr.isEmpty()) {
        lines << "Deck " + m_deckNr + QStringLiteral(" :");
    }
    if (m_showTrackInfoArtist && !m_artist.isEmpty()) {
        lines << m_artist;
    }
    if (m_showTrackInfoTitle && !m_title.isEmpty()) {
        lines << m_title;
    }

    QStringList timeParts;
    if (m_showTrackInfoTimeElapsed) {
        timeParts << formatTime(elapsedSeconds());
    }
    if (m_showTrackInfoTimeRemaining) {
        timeParts << formatTime(remainingRealSeconds());
    }
    if (!timeParts.isEmpty()) {
        lines << QStringLiteral("[") + timeParts.join(QStringLiteral("//")) + QStringLiteral("]");
    }

    return lines;
}

void WaveformRenderTrackInfo::drawTextLines(QPainter* painter,
        const QStringList& lines,
        const QRectF& anchorRect,
        HorizontalAlign hAlign,
        VerticalAlign vAlign,
        int pointSize) {
    if (lines.isEmpty()) {
        return;
    }

    QFont font = painter->font();
    font.setPointSize(std::max(4, pointSize));
    font.setBold(m_style.bold);
    painter->setFont(font);

    const QFontMetrics fm(font);

    int maxWidth = 0;
    int totalHeight = 0;
    for (const QString& line : lines) {
        const QRect r = fm.boundingRect(line);
        maxWidth = std::max(maxWidth, r.width());
        totalHeight += fm.height();
    }

    const int padding = m_style.padding;
    const int blockWidth = maxWidth + padding * 2;
    const int blockHeight = totalHeight + padding * 2;

    double x = anchorRect.left() + m_style.margin;
    double y = anchorRect.top() + m_style.margin;

    switch (hAlign) {
    case HorizontalAlign::Center:
        x = anchorRect.center().x() - blockWidth / 2.0;
        break;
    case HorizontalAlign::Right:
        x = anchorRect.right() - blockWidth - m_style.margin;
        break;
    case HorizontalAlign::Left:
    default:
        x = anchorRect.left() + m_style.margin;
        break;
    }

    switch (vAlign) {
    case VerticalAlign::Center:
        y = anchorRect.center().y() - blockHeight / 2.0;
        break;
    case VerticalAlign::Bottom:
        y = anchorRect.bottom() - blockHeight - m_style.margin;
        break;
    case VerticalAlign::Top:
    default:
        y = anchorRect.top() + m_style.margin;
        break;
    }

    // Clamp inside the waveform rect
    x = std::clamp(x,
            anchorRect.left() + m_style.margin,
            anchorRect.right() - blockWidth - m_style.margin);
    y = std::clamp(y,
            anchorRect.top() + m_style.margin,
            anchorRect.bottom() - blockHeight - m_style.margin);

    const QRectF blockRect(x, y, blockWidth, blockHeight);

    if (m_style.showBackground && m_style.backgroundOpacity > 0) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(m_style.backgroundColor);
        painter->drawRoundedRect(blockRect, 3, 3);
    }

    painter->setPen(QPen(m_style.textColor, 1));

    double lineY = blockRect.top() + padding + fm.ascent();
    for (const QString& line : lines) {
        painter->drawText(QPointF(blockRect.left() + padding, lineY), line);
        lineY += fm.height();
    }
}

void WaveformRenderTrackInfo::draw(QPainter* painter, QPaintEvent* /*event*/) {
    getPollingProxiesValues();

    if (!m_showTrackInfo || !m_visible) {
        return;
    }

    const float rendererWidth = m_pWaveformRenderer->getWidth();
    const float rendererHeight = m_pWaveformRenderer->getHeight();
    const QSizeF currentRendererSize(rendererWidth, rendererHeight);

    if (currentRendererSize != m_previousRendererSize) {
        m_previousRendererSize = currentRendererSize;
        if (showDebugWaveformRenderTrackInfo) {
            qDebug() << "[WaveformRenderTrackInfo] Renderer size changed to:"
                     << rendererWidth << "x" << rendererHeight;
        }
    }

    TrackPointer pTrack = m_pWaveformRenderer->getTrackInfo();
    if (!pTrack) {
        return;
    }

    updateTrackMetadata();
    if (m_trackLengthSeconds <= 0.0) {
        return;
    }

    if (m_pPlayPositionCO) {
        const double newPos = m_pPlayPositionCO->get();
        if (std::abs(newPos - m_currentPlayPosition) > kPlayPositionEpsilon) {
            m_currentPlayPosition = newPos;
        }
    }
    if (m_pRateRatioCO) {
        const double newRate = m_pRateRatioCO->get();
        if (std::abs(newRate - m_currentRateRatio) > kRateEpsilon) {
            m_currentRateRatio = newRate;
        }
    }

    PainterScope scope(painter);
    painter->setRenderHint(QPainter::Antialiasing);

    const QRectF anchorRect(0, 0, rendererWidth, rendererHeight);
    const HorizontalAlign hAlign = static_cast<HorizontalAlign>(
            std::clamp(m_showTrackInfoHorizontalAlign, 0, 2));
    const VerticalAlign vAlign = static_cast<VerticalAlign>(
            std::clamp(m_showTrackInfoVerticalAlign, 0, 2));

    if (m_showTrackInfoTextHeightLimit == 0) {
        // Single line
        const QString line = buildSingleLineText();
        drawTextLines(painter, {line}, anchorRect, hAlign, vAlign, m_showTrackInfoTextPointSize);
    } else {
        // Multi-line
        const QStringList lines = buildMultiLineText();
        drawTextLines(painter, lines, anchorRect, hAlign, vAlign, m_showTrackInfoTextPointSize);
    }
}
