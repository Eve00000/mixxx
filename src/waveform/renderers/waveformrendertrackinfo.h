#pragma once

#include <QColor>
#include <QDomNode>
#include <QFont>
#include <QPen>
#include <QString>

#include "control/controlproxy.h"
#include "control/pollingcontrolproxy.h"
#include "track/track.h"
#include "waveform/renderers/waveformrendererabstract.h"

class SkinContext;
class QPainter;

class WaveformRenderTrackInfo : public WaveformRendererAbstract {
  public:
    explicit WaveformRenderTrackInfo(WaveformWidgetRenderer* renderer);
    ~WaveformRenderTrackInfo() override = default;

    void setup(const QDomNode& node, const SkinContext& skinContext) override;
    void draw(QPainter* painter, QPaintEvent* event) override;
    void onSetTrack() override;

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

    void initPlayPositionControl();
    void initRateRatioControl();
    void initTrackControls();
    double elapsedSeconds() const;
    double remainingRealSeconds() const;

    void getPollingProxiesValues();
    void updateTrackMetadata();
    QString formatTime(double seconds) const;
    QString buildSingleLineText() const;
    QStringList buildMultiLineText() const;

    void drawTextLines(QPainter* painter,
            const QStringList& lines,
            const QRectF& anchorRect,
            HorizontalAlign hAlign,
            VerticalAlign vAlign,
            int pointSize);

    // Controls
    std::unique_ptr<ControlProxy> m_pPlayPositionCO;
    std::unique_ptr<ControlProxy> m_pRateRatioCO;
    std::unique_ptr<ControlProxy> m_pDurationCO;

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

    // Cached preference values (updated each draw via pollPreferences)
    bool m_showTrackInfo = true;
    bool m_showTrackInfoDeckNr = true;
    bool m_showTrackInfoTitle = true;
    bool m_showTrackInfoArtist = true;
    bool m_showTrackInfoTimeElapsed = true;
    bool m_showTrackInfoTimeRemaining = true;
    int m_showTrackInfoHorizontalAlign = 2; // Bottom by default (per spec)
    int m_showTrackInfoVerticalAlign = 0;   // Left by default (per spec)
    int m_showTrackInfoTextPointSize = 12;
    int m_showTrackInfoTextHeightLimit = 0; // 0 = 1 line, 1 = multi-line

    // Cached state
    QString m_title;
    QString m_artist;
    QString m_deckNr;
    double m_currentPlayPosition = 0.0;
    double m_currentRateRatio = 1.0;
    double m_trackLengthSeconds = 0.0;
    bool m_visible = true;

    int m_lastTrackId = -1;

    Style m_style;
    QSizeF m_previousRendererSize;
};
