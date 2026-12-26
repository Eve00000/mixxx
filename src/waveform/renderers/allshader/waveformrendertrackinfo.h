#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <memory>

#include "control/controlproxy.h"
#include "control/pollingcontrolproxy.h"
#include "rendergraph/geometrynode.h"
#include "rendergraph/node.h"
#include "track/trackid.h"
#include "waveform/renderers/waveformrendertrackinfobase.h"

class QDomNode;

namespace rendergraph {
class GeometryNode;
class Context;
} // namespace rendergraph

namespace allshader {
class DigitsRenderNode;
class WaveformRenderTrackInfo;
} // namespace allshader

class WaveformTrackInfoNode;
class ControlProxy;

class allshader::WaveformRenderTrackInfo : public WaveformRenderTrackInfoBase,
                                           public rendergraph::Node {
    Q_OBJECT

  public:
    explicit WaveformRenderTrackInfo(WaveformWidgetRenderer* waveformWidget,
            ::WaveformRendererAbstract::PositionSource type =
                    ::WaveformRendererAbstract::Play);
    ~WaveformRenderTrackInfo() override = default;

    void draw(QPainter* painter, QPaintEvent* event) override final;
    void setup(const QDomNode& node, const SkinContext& skinContext) override;
    bool init() override;
    void update() override;
    bool isSubtreeBlocked() const override;

  protected:
    void updateKeyTextures() override;

  private:
    enum class VerticalAlign { Top = 0,
        Center = 1,
        Bottom = 2 };
    enum class HorizontalAlign { Left = 0,
        Center = 1,
        Right = 2 };

    struct Style {
        QColor textColor = QColor(255, 255, 255);
        int fontOpacity = 255;
        bool bold = true;
        QColor backgroundColor = QColor(0, 0, 0);
        int backgroundOpacity = 0;
        int padding = 4;
        int margin = 8;
        bool showBackground = false;
    };

    void getPollingProxiesValues();
    void updateTrackMetadata();
    QString formatTime(double seconds) const;
    QString buildSingleLineText() const;
    QStringList buildMultiLineText() const;

    // Build the text content as a full QImage sized to the waveform area
    QImage createFullImage(float width, float height);

    // Draw the text block into the image (matching legacy drawTextLines)
    void drawTextBlock(QPainter& painter,
            float width,
            float height,
            const QStringList& lines,
            int pointSize);

    // Render graph node management (same pattern as WaveformRenderKeyCurve)
    void createNode(const QImage& image);
    void updateNode();

    // Controls
    std::unique_ptr<ControlProxy> m_pPlayPositionCO;
    std::unique_ptr<ControlProxy> m_pRateRatioCO;

    // Polling preferences
    PollingControlProxy m_proxyShowTrackInfo;
    PollingControlProxy m_proxyShowDeckNr;
    PollingControlProxy m_proxyShowTitle;
    PollingControlProxy m_proxyShowArtist;
    PollingControlProxy m_proxyShowTimeElapsed;
    PollingControlProxy m_proxyShowTimeRemaining;
    PollingControlProxy m_proxyHorizontalAlign;
    PollingControlProxy m_proxyVerticalAlign;
    PollingControlProxy m_proxyTextPointSize;
    PollingControlProxy m_proxyTextHeightLimit;

    // Cached preference values
    bool m_showTrackInfo = true;
    bool m_showTrackInfoDeckNr = true;
    bool m_showTrackInfoTitle = true;
    bool m_showTrackInfoArtist = true;
    bool m_showTrackInfoTimeElapsed = true;
    bool m_showTrackInfoTimeRemaining = true;
    int m_showTrackInfoHorizontalAlign = 2; // bottom default
    int m_showTrackInfoVerticalAlign = 0;   // left default
    int m_showTrackInfoTextPointSize = 24;
    int m_showTrackInfoTextHeightLimit = 0; // 0 = 1 line, 1 = multi

    // Cached metadata
    QString m_title;
    QString m_artist;
    QString m_deckNr;
    double m_currentPlayPosition = 0.0;
    double m_currentRateRatio = 1.0;
    double m_trackLengthSeconds = 0.0;
    TrackId m_lastTrackId;

    WaveformTrackInfoNode* m_pTrackInfoNode;
    rendergraph::Node* m_pTrackInfoNodesParent;
    QImage m_pendingImage;

    bool m_visible = true;
    bool m_isSlipRenderer = false;
    QSizeF m_previousRendererSize;

    Style m_style;
};
