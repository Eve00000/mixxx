#include "waveform/renderers/allshader/waveformrendertrackinfo.h"

#include <QDebug>
#include <QFontMetrics>
#include <QPainter>
#include <QSizeF>
#include <algorithm>
#include <cmath>

#include "moc_waveformrendertrackinfo.cpp"
#include "rendergraph/context.h"
#include "rendergraph/geometry.h"
#include "rendergraph/geometrynode.h"
#include "rendergraph/material/texturematerial.h"
#include "rendergraph/texture.h"
#include "rendergraph/vertexupdaters/texturedvertexupdater.h"
#include "track/track.h"
#include "waveform/renderers/waveformwidgetrenderer.h"

using namespace rendergraph;

class WaveformTrackInfoNode : public rendergraph::GeometryNode {
  public:
    WaveformTrackInfoNode(rendergraph::Context* pContext,
            const QImage& image) {
        initForRectangles<TextureMaterial>(1);
        updateTexture(pContext, image);
    }

    void updateTexture(rendergraph::Context* pContext, const QImage& image) {
        dynamic_cast<TextureMaterial&>(material())
                .setTexture(std::make_unique<Texture>(pContext, image));
        m_textureWidth = static_cast<float>(image.width());
        m_textureHeight = static_cast<float>(image.height());
    }

    void updatePosition(float x, float y, float devicePixelRatio) {
        TexturedVertexUpdater vertexUpdater{
                geometry().vertexDataAs<Geometry::TexturedPoint2D>()};
        vertexUpdater.addRectangle({x, y},
                {x + m_textureWidth / devicePixelRatio,
                        y + m_textureHeight / devicePixelRatio},
                {0.f, 0.f},
                {1.f, 1.f});
        markDirtyGeometry();
        markDirtyMaterial();
    }

    float textureWidth() const {
        return m_textureWidth;
    }
    float textureHeight() const {
        return m_textureHeight;
    }

  private:
    float m_textureWidth{};
    float m_textureHeight{};
};

namespace allshader {
constexpr bool showDebugAllshaderWaveformRenderTrackInfo = false;
constexpr double kPlayPositionEpsilon = 0.001;

WaveformRenderTrackInfo::WaveformRenderTrackInfo(
        WaveformWidgetRenderer* waveformWidget,
        ::WaveformRendererAbstract::PositionSource type)
        : WaveformRenderTrackInfoBase(waveformWidget, false),
          m_pPlayPositionCO(nullptr),
          m_pRateRatioCO(nullptr),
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
          m_showTrackInfoHorizontalAlign(2),
          m_showTrackInfoVerticalAlign(0),
          m_showTrackInfoTextPointSize(24),
          m_showTrackInfoTextHeightLimit(0),
          m_title(),
          m_artist(),
          m_deckNr(),
          m_currentPlayPosition(0.0),
          m_currentRateRatio(1.0),
          m_trackLengthSeconds(0.0),
          m_lastTrackId(),
          m_pTrackInfoNode(nullptr),
          m_pTrackInfoNodesParent(nullptr),
          m_pendingImage(),
          m_visible(true),
          m_isSlipRenderer(type == ::WaveformRendererAbstract::Slip),
          m_previousRendererSize(0, 0),
          m_style() {
    auto pNode = std::make_unique<rendergraph::Node>();
    m_pTrackInfoNodesParent = pNode.get();
    appendChildNode(std::move(pNode));

    if (!m_pWaveformRenderer->getGroup().isEmpty()) {
        m_pPlayPositionCO = std::make_unique<ControlProxy>(
                m_pWaveformRenderer->getGroup(), "playposition");
        m_currentPlayPosition = m_pPlayPositionCO->get();
        m_pRateRatioCO = std::make_unique<ControlProxy>(
                m_pWaveformRenderer->getGroup(), "rate_ratio");
        m_currentRateRatio = m_pRateRatioCO->get();
    }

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

    WaveformRenderTrackInfoBase::setup(node, skinContext);
}

void WaveformRenderTrackInfo::draw(QPainter* painter, QPaintEvent* event) {
    Q_UNUSED(painter);
    Q_UNUSED(event);
    DEBUG_ASSERT(false);
}

void WaveformRenderTrackInfo::updateKeyTextures() {
    // not used
}

bool WaveformRenderTrackInfo::init() {
    if (showDebugAllshaderWaveformRenderTrackInfo) {
        qDebug() << "[WaveformRenderTrackInfo - Allshader] init called";
    }
    return true;
}

bool WaveformRenderTrackInfo::isSubtreeBlocked() const {
    return m_isSlipRenderer && !m_pWaveformRenderer->isSlipActive();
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

    if (showDebugAllshaderWaveformRenderTrackInfo) {
        qDebug() << "[WaveformRenderTrackInfo - Allshader] polled preferences -"
                 << "enabled:" << m_showTrackInfo
                 << "title:" << m_showTrackInfoTitle
                 << "artist:" << m_showTrackInfoArtist
                 << "decknr:" << m_showTrackInfoDeckNr
                 << "elapsed:" << m_showTrackInfoTimeElapsed
                 << "remaining:" << m_showTrackInfoTimeRemaining
                 << "hAlign:" << m_showTrackInfoHorizontalAlign
                 << "vAlign:" << m_showTrackInfoVerticalAlign
                 << "pointSize:" << m_showTrackInfoTextPointSize
                 << "heightLimit:" << m_showTrackInfoTextHeightLimit;
    }
}

void WaveformRenderTrackInfo::updateTrackMetadata() {
    TrackPointer pTrack = m_pWaveformRenderer->getTrackInfo();
    if (!pTrack) {
        m_title.clear();
        m_artist.clear();
        m_trackLengthSeconds = 0.0;
        return;
    }

    m_trackLengthSeconds = pTrack->getDuration();

    const TrackId currentTrackId = pTrack->getId();
    if (currentTrackId != m_lastTrackId || m_title.isEmpty()) {
        m_title = pTrack->getTitle();
        m_artist = pTrack->getArtist();

        const QString group = m_pWaveformRenderer->getGroup();
        QString deckStr;
        for (QChar ch : group) {
            if (ch.isDigit()) {
                deckStr.append(ch);
            }
        }
        m_deckNr = deckStr;
        m_lastTrackId = currentTrackId;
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

QString WaveformRenderTrackInfo::buildSingleLineText() const {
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
        const double elapsed = std::clamp(m_currentPlayPosition, 0.0, 1.0) * m_trackLengthSeconds;
        timeParts << formatTime(elapsed);
    }
    if (m_showTrackInfoTimeRemaining) {
        const double remainingTrackTime =
                (1.0 - std::clamp(m_currentPlayPosition, 0.0, 1.0)) * m_trackLengthSeconds;
        const double rate = (m_currentRateRatio > 0.0) ? m_currentRateRatio : 1.0;
        timeParts << formatTime(remainingTrackTime / rate);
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
        const double elapsed = std::clamp(m_currentPlayPosition, 0.0, 1.0) * m_trackLengthSeconds;
        timeParts << formatTime(elapsed);
    }
    if (m_showTrackInfoTimeRemaining) {
        const double remainingTrackTime =
                (1.0 - std::clamp(m_currentPlayPosition, 0.0, 1.0)) * m_trackLengthSeconds;
        const double rate = (m_currentRateRatio > 0.0) ? m_currentRateRatio : 1.0;
        timeParts << formatTime(remainingTrackTime / rate);
    }
    if (!timeParts.isEmpty()) {
        lines << QStringLiteral("[") + timeParts.join(QStringLiteral("//")) + QStringLiteral("]");
    }

    return lines;
}

void WaveformRenderTrackInfo::drawTextBlock(QPainter& painter,
        float width,
        float height,
        const QStringList& lines,
        int pointSize) {
    if (lines.isEmpty()) {
        return;
    }

    QFont font = painter.font();
    font.setPointSize(std::max(4, pointSize));
    font.setBold(m_style.bold);
    painter.setFont(font);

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

    const HorizontalAlign hAlign = static_cast<HorizontalAlign>(
            std::clamp(m_showTrackInfoHorizontalAlign, 0, 2));
    const VerticalAlign vAlign = static_cast<VerticalAlign>(
            std::clamp(m_showTrackInfoVerticalAlign, 0, 2));

    const float margin = static_cast<float>(m_style.margin);

    float x = margin;
    float y = margin;

    switch (hAlign) {
    case HorizontalAlign::Center:
        x = width / 2.0f - blockWidth / 2.0f;
        break;
    case HorizontalAlign::Right:
        x = width - blockWidth - margin;
        break;
    case HorizontalAlign::Left:
    default:
        x = margin;
        break;
    }

    switch (vAlign) {
    case VerticalAlign::Center:
        y = height / 2.0f - blockHeight / 2.0f;
        break;
    case VerticalAlign::Bottom:
        y = height - blockHeight - margin;
        break;
    case VerticalAlign::Top:
    default:
        y = margin;
        break;
    }

    // Clamp inside the waveform rect
    x = std::clamp(x, margin, width - blockWidth - margin);
    y = std::clamp(y, margin, height - blockHeight - margin);

    const QRectF blockRect(x, y, blockWidth, blockHeight);

    if (m_style.showBackground && m_style.backgroundOpacity > 0) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_style.backgroundColor);
        painter.drawRoundedRect(blockRect, 3, 3);
    }

    painter.setPen(QPen(m_style.textColor, 1));

    double lineY = blockRect.top() + padding + fm.ascent();
    for (const QString& line : lines) {
        painter.drawText(QPointF(blockRect.left() + padding, lineY), line);
        lineY += fm.height();
    }
}

QImage WaveformRenderTrackInfo::createFullImage(float width, float height) {
    if (width <= 0.0f || height <= 0.0f) {
        return QImage();
    }

    QImage image(static_cast<int>(width),
            static_cast<int>(height),
            QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);

    QStringList lines;
    if (m_showTrackInfoTextHeightLimit == 0) {
        lines << buildSingleLineText();
    } else {
        lines = buildMultiLineText();
    }

    drawTextBlock(painter, width, height, lines, m_showTrackInfoTextPointSize);

    painter.end();
    return image;
}

void WaveformRenderTrackInfo::createNode(const QImage& image) {
    if (m_pTrackInfoNode) {
        return;
    }

    m_pendingImage = image;
    if (showDebugAllshaderWaveformRenderTrackInfo) {
        qDebug() << "[WaveformRenderTrackInfo - Allshader] Waiting for context to create node";
    }
}

void WaveformRenderTrackInfo::updateNode() {
    if (!m_pendingImage.isNull()) {
        if (showDebugAllshaderWaveformRenderTrackInfo) {
            qDebug() << "[WaveformRenderTrackInfo - Allshader] Context available, creating node";
        }
        auto pNode = std::make_unique<WaveformTrackInfoNode>(
                m_pWaveformRenderer->getContext(), m_pendingImage);
        m_pTrackInfoNode = pNode.get();
        m_pTrackInfoNodesParent->appendChildNode(std::move(pNode));
        m_pendingImage = QImage();
    }

    if (!m_pTrackInfoNode) {
        return;
    }

    const float width = static_cast<float>(m_pWaveformRenderer->getWidth());
    const float height = static_cast<float>(m_pWaveformRenderer->getBreadth());
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }

    // Rebuild image every frame (text position/size may change)
    // Cheap because the image is only text rendering
    QImage fullImage = createFullImage(width, height);
    if (fullImage.isNull()) {
        return;
    }

    auto texture = std::make_unique<rendergraph::Texture>(
            m_pWaveformRenderer->getContext(), fullImage);
    dynamic_cast<rendergraph::TextureMaterial&>(m_pTrackInfoNode->material())
            .setTexture(std::move(texture));
    m_pTrackInfoNode->markDirtyMaterial();

    const float devicePixelRatio =
            static_cast<float>(m_pWaveformRenderer->getDevicePixelRatio());
    m_pTrackInfoNode->updatePosition(0, 0, devicePixelRatio);
    m_pTrackInfoNode->markDirtyGeometry();
}

void WaveformRenderTrackInfo::update() {
    if (isSubtreeBlocked()) {
        return;
    }

    // Always poll preferences so UI toggles take effect immediately
    getPollingProxiesValues();

    if (!m_showTrackInfo || !m_visible) {
        return;
    }

    const float width = static_cast<float>(m_pWaveformRenderer->getWidth());
    const float height = static_cast<float>(m_pWaveformRenderer->getBreadth());
    const QSizeF currentRendererSize(width, height);

    const bool sizeChanged = (currentRendererSize != m_previousRendererSize);
    if (sizeChanged) {
        m_previousRendererSize = currentRendererSize;
        if (showDebugAllshaderWaveformRenderTrackInfo) {
            qDebug() << "[WaveformRenderTrackInfo - Allshader] Renderer size changed to:"
                     << width << "x" << height;
        }
        if (m_pTrackInfoNode) {
            m_pTrackInfoNodesParent->removeChildNode(m_pTrackInfoNode);
            m_pTrackInfoNode = nullptr;
        }
        m_pendingImage = QImage();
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
        m_currentRateRatio = m_pRateRatioCO->get();
    }

    // Create initial pending image if needed
    if (!m_pTrackInfoNode && m_pendingImage.isNull()) {
        QImage image = createFullImage(width, height);
        createNode(image);
    } else if (sizeChanged && m_pTrackInfoNode) {
        QImage image = createFullImage(width, height);
        m_pTrackInfoNodesParent->removeChildNode(m_pTrackInfoNode);
        m_pTrackInfoNode = nullptr;
        createNode(image);
    }

    updateNode();
}

} // namespace allshader
