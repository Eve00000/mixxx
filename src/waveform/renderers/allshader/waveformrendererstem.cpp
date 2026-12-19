#include "waveform/renderers/allshader/waveformrendererstem.h"

#include <QFont>
#include <QImage>
#include <QOpenGLTexture>
#include <cmath>

#include "control/controlproxy.h"
#include "control/pollingcontrolproxy.h"
#include "engine/channels/enginedeck.h"
#include "engine/engine.h"
#include "rendergraph/material/rgbamaterial.h"
#include "rendergraph/vertexupdaters/rgbavertexupdater.h"
#include "track/track.h"
#include "util/assert.h"
#include "util/math.h"
#include "waveform/renderers/waveformwidgetrenderer.h"
#include "waveform/waveform.h"
#include "waveform/waveformwidgetfactory.h"

namespace {
#ifdef __SCENEGRAPH__
// FIXME this is a workaround an issue with waveform only drawing partially in
// SG. The workaround is to reduce the the number of vertices, by reducing the
// precision of waveform strips.
const float kPixelPerStrip = 2;
#else
const float kPixelPerStrip = 1;
#endif

// The shadow of the part of a stem that a lower volume or a mute takes away
// (the waveform at full volume, darkened): the opacity relative to the stem's
// own opacity, how much darker than the stem color (QColor::darker factor,
// 100 = same), and the smallest height in pixels that is worth drawing.
constexpr float kShadowOpacity = 0.35f;
constexpr int kShadowDarken = 150; // orig 200
constexpr float kMinShadowHeight = 0.5f;
} // namespace

using namespace rendergraph;

namespace allshader {

WaveformRendererStem::WaveformRendererStem(
        WaveformWidgetRenderer* waveformWidget,
        ::WaveformRendererAbstract::PositionSource type,
        ::WaveformRendererSignalBase::Options options)
        : WaveformRendererSignalBase(waveformWidget, options),
          m_isSlipRenderer(type == ::WaveformRendererAbstract::Slip),
          m_splitStemTracks(false),
          m_showOriginalPremix(false),
          m_outlineOpacity(0.15f),
          m_opacity(0.75f) {
    initForRectangles<RGBAMaterial>(0);
    setUsePreprocess(true);
}

void WaveformRendererStem::onSetup(const QDomNode&) {
}

bool WaveformRendererStem::init() {
    m_pStemGain.clear();
    m_pStemMute.clear();
    const QString kWaveformGroup(QStringLiteral("[Waveform]"));

    PollingControlProxy proxyExpanded(m_pWaveformRenderer->getGroup(),
            QStringLiteral("stem_controls_expanded"),
            ControlFlag::AllowMissingOrInvalid);
    m_stemControlsExpanded = proxyExpanded.get() > 0.0;

    PollingControlProxy proxyControlsLarge(QStringLiteral("[Skin]"),
            QStringLiteral("waveform_controls_large"),
            ControlFlag::AllowMissingOrInvalid);
    m_stemControlsLarge = proxyControlsLarge.get() > 0.0;

    PollingControlProxy proxySplit(kWaveformGroup,
            QStringLiteral("stem_split_tracks"),
            ControlFlag::AllowMissingOrInvalid);
    m_useStemSplitTracks = proxySplit.get() > 0.0;

    if (m_pWaveformRenderer->getGroup().isEmpty()) {
        return true;
    }

    for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; stemIdx++) {
        QString stemGroup = EngineDeck::getGroupForStem(m_pWaveformRenderer->getGroup(), stemIdx);
        if (stemIdx == 0) {
            m_pStemGain.emplace_back(nullptr);
        } else {
            m_pStemGain.emplace_back(
                    std::make_unique<ControlProxy>(stemGroup, QStringLiteral("volume")));
        }

        m_pStemMute.emplace_back(
                std::make_unique<ControlProxy>(stemGroup, QStringLiteral("mute")));

        // Reordering works in COMBINED mode (when split is false)
        auto bringToForeground = [this, stemIdx](double) {
            // Check if we're currently in split mode (combined split state)
            if (m_stemControlsLarge) {
                m_currentlySplit = m_useStemSplitTracks;
            } else {
                m_currentlySplit = m_stemControlsExpanded && m_useStemSplitTracks;
            }
            if (!m_reorderOnChange || m_currentlySplit) {
                return;
            }
            // Remove the stem from its current position and move to end (will
            // be drawn on top/front)
            m_stackOrder.removeAll(stemIdx);
            m_stackOrder.append(stemIdx);
            markDirtyGeometry();
        };
        if (m_pStemGain.back()) {
            m_pStemGain.back()->connectValueChanged(this, bringToForeground);
        }
        m_pStemMute.back()->connectValueChanged(this, bringToForeground);
    }

    m_stackOrder.resize(mixxx::kMaxSupportedStems);
    std::iota(m_stackOrder.begin(), m_stackOrder.end(), 0);

#ifndef __SCENEGRAPH__
    auto* pWaveformWidgetFactory = WaveformWidgetFactory::instance();
    setSplitStemTracks(pWaveformWidgetFactory->isStemSplitTracks());
    connect(pWaveformWidgetFactory,
            &WaveformWidgetFactory::stemSplitTracksChanged,
            this,
            &WaveformRendererStem::setSplitStemTracks);
    setReorderOnChange(pWaveformWidgetFactory->isStemReorderOnChange());
    connect(pWaveformWidgetFactory,
            &WaveformWidgetFactory::stemReorderOnChangeChanged,
            this,
            &WaveformRendererStem::setReorderOnChange);
    setOutlineOpacity(pWaveformWidgetFactory->getStemOutlineOpacity());
    connect(pWaveformWidgetFactory,
            &WaveformWidgetFactory::stemOutlineOpacityChanged,
            this,
            &WaveformRendererStem::setOutlineOpacity);
    setOpacity(pWaveformWidgetFactory->getStemOpacity());
    connect(pWaveformWidgetFactory,
            &WaveformWidgetFactory::stemOpacityChanged,
            this,
            &WaveformRendererStem::setOpacity);
#endif

    updateSplitState();
    return true;
}

void WaveformRendererStem::onStemControlsExpandedChanged(double value) {
    Q_UNUSED(value);
    if (m_stemControlsLarge) {
        m_shouldSplit = m_useStemSplitTracks;
    } else {
        m_shouldSplit = m_stemControlsExpanded && m_useStemSplitTracks;
    }
    if (m_splitStemTracks != m_shouldSplit) {
        m_splitStemTracks = m_shouldSplit;
        markDirtyGeometry();
    }
}

void WaveformRendererStem::onUseStemSplitTracksChanged(double value) {
    Q_UNUSED(value);
    if (m_stemControlsLarge) {
        m_shouldSplit = m_useStemSplitTracks;
    } else {
        m_shouldSplit = m_stemControlsExpanded && m_useStemSplitTracks;
    }
    if (m_splitStemTracks != m_shouldSplit) {
        m_splitStemTracks = m_shouldSplit;
        markDirtyGeometry();
    }
}

void WaveformRendererStem::updateSplitState() {
    if (m_stemControlsLarge) {
        m_shouldSplit = m_useStemSplitTracks;
    } else {
        m_shouldSplit = m_stemControlsExpanded && m_useStemSplitTracks;
    }
    if (m_splitStemTracks != m_shouldSplit) {
        m_splitStemTracks = m_shouldSplit;
        markDirtyGeometry();
    }
}

void WaveformRendererStem::preprocess() {
    if (!preprocessInner()) {
        if (geometry().vertexCount() != 0) {
            geometry().allocate(0);
            markDirtyGeometry();
        }
    }
}

bool WaveformRendererStem::preprocessInner() {
    TrackPointer pTrack = m_pWaveformRenderer->getTrackInfo();
    if (!pTrack || (m_isSlipRenderer && !m_pWaveformRenderer->isSlipActive())) {
        return false;
    }

    auto stemInfo = pTrack->getStemInfo();
    if (stemInfo.isEmpty()) {
        return false;
    }

    ConstWaveformPointer waveform = pTrack->getWaveform();
    if (waveform.isNull()) {
        return false;
    }

    const WaveformData* data = waveform->data();
    if (!data || waveform->getDataSize() <= 1 || !waveform->hasStem()) {
        return false;
    }

    const uint selectedStems = m_pWaveformRenderer->getSelectedStems();

    // const float devicePixelRatio = m_pWaveformRenderer->getDevicePixelRatio();
    const float devicePixelRatio = static_cast<float>(m_pWaveformRenderer->getDevicePixelRatio());
    const int length = static_cast<int>(m_pWaveformRenderer->getLength());
    const int pixelLength = static_cast<int>(length * devicePixelRatio);
    // const int stripLength = static_cast<int>(static_cast<float>(pixelLength) / kPixelPerStrip);
    const int stripLength = static_cast<int>(std::ceil(pixelLength / kPixelPerStrip));
    const float invDevicePixelRatio = kPixelPerStrip / devicePixelRatio;
    const float halfStripSize = kPixelPerStrip / 2.0f / devicePixelRatio;

    float allGain = 1.0f;
    getGains(&allGain, nullptr, nullptr, nullptr);

    const float breadth = static_cast<float>(m_pWaveformRenderer->getBreadth());

    // The stem settings, read again every frame so a change is seen at once
    PollingControlProxy proxyStemExpanded(m_pWaveformRenderer->getGroup(),
            QStringLiteral("stem_controls_expanded"),
            ControlFlag::AllowMissingOrInvalid);
    m_stemControlsExpanded = proxyStemExpanded.get() > 0.0;

    PollingControlProxy proxyStemSplit(QStringLiteral("[Waveform]"),
            QStringLiteral("stem_split_tracks"),
            ControlFlag::AllowMissingOrInvalid);
    m_useStemSplitTracks = proxyStemSplit.get() > 0.0;

    // Skin preference: show the original premix strip
    PollingControlProxy proxyShowOriginalPremix(QStringLiteral("[Skin]"),
            QStringLiteral("show_original_premix"),
            ControlFlag::AllowMissingOrInvalid);
    m_showOriginalPremix = proxyShowOriginalPremix.get() > 0.0;

    PollingControlProxy proxyControlsLarge(QStringLiteral("[Skin]"),
            QStringLiteral("waveform_controls_large"),
            ControlFlag::AllowMissingOrInvalid);
    m_stemControlsLarge = proxyControlsLarge.get() > 0.0;

    const bool premixMuted = (m_pStemMute.size() > 0.0) ? m_pStemMute[0]->toBool() : false;
    const bool showPremix = m_showOriginalPremix && !premixMuted;

    // Are all 4 stems muted?
    bool allStemsMuted = true;
    for (int stemIdx = 1; stemIdx < mixxx::kMaxSupportedStems; ++stemIdx) {
        const bool isMuted = (m_pStemMute.size() > static_cast<size_t>(stemIdx))
                ? m_pStemMute[stemIdx]->toBool()
                : true;
        if (!isMuted) {
            allStemsMuted = false;
            break;
        }
    }

    if (m_showOriginalPremix) {
        if (showPremix && allStemsMuted) {
            m_useSplitMode = false;
        } else if (showPremix && !allStemsMuted) {
            if (m_stemControlsLarge) {
                m_useSplitMode = true;
            } else {
                if (m_stemControlsExpanded) {
                    if (m_useStemSplitTracks) {
                        m_useSplitMode = true;
                    } else {
                        m_useSplitMode = false;
                    }
                } else {
                    m_useSplitMode = false;
                }
            }
        } else if (!showPremix && !allStemsMuted) {
            if (m_stemControlsLarge) {
                m_useSplitMode = true;
            } else {
                if (m_stemControlsExpanded) {
                    if (m_useStemSplitTracks) {
                        m_useSplitMode = true;
                    } else {
                        m_useSplitMode = false;
                    }
                } else {
                    m_useSplitMode = false;
                }
            }
        }
    } else {
        if (m_stemControlsLarge) {
            m_useSplitMode = true;
        } else {
            if (m_stemControlsExpanded) {
                if (m_useStemSplitTracks) {
                    m_useSplitMode = true;
                } else {
                    m_useSplitMode = false;
                }
            } else {
                m_useSplitMode = false;
            }
        }
    }

    if (m_splitStemTracks != m_useSplitMode) {
        m_splitStemTracks = m_useSplitMode;
        markDirtyGeometry();
    }

    // Number of strips in split mode. With premix shown: 1 premix + 4 stems.
    const int numStripsToShow = m_splitStemTracks ? (showPremix ? 5 : 4) : 1;
    const float stemBreadth = m_splitStemTracks
            ? breadth / static_cast<float>(numStripsToShow)
            : breadth;
    const float halfBreadth = stemBreadth / 2.0f;

    const float heightFactor = allGain * halfBreadth / m_maxValue;

    const int dataSize = waveform->getDataSize();
    const double visualFramesSize = dataSize / 2.0;

    const double firstVisualFrame =
            m_pWaveformRenderer->getFirstDisplayedPosition(
                    m_isSlipRenderer ? ::WaveformRendererAbstract::Slip
                                     : ::WaveformRendererAbstract::Play) *
            visualFramesSize;
    const double lastVisualFrame =
            m_pWaveformRenderer->getLastDisplayedPosition(
                    m_isSlipRenderer ? ::WaveformRendererAbstract::Slip
                                     : ::WaveformRendererAbstract::Play) *
            visualFramesSize;

    /*const double visualIncrementPerPixel = (lastVisualFrame - firstVisualFrame) / stripLength;*/
    const double visualIncrementPerPixel =
            (lastVisualFrame - firstVisualFrame) / static_cast<double>(pixelLength);
    if (visualIncrementPerPixel == 0.0) {
        return false;
    }
    const double visualIncrementPerStrip = visualIncrementPerPixel * kPixelPerStrip;

    double xVisualFrame = qRound(firstVisualFrame / visualIncrementPerPixel) *
            visualIncrementPerPixel;

    const int numVerticesPerLine = 6;
    const int numStemsToDraw = mixxx::audio::ChannelCount::stem() - 1;
    const int layersPerStem = 2;
    // The premix composite draws up to 4 extra rectangles per pixel column in
    // addition to the stems.
    /*const int reservedCeiling =
            numVerticesPerLine * layersPerStem * (numStemsToDraw + 1) * stripLength;*/
    // Worst case per pixel column: the premix composite (one rectangle per stem)
    // and the stems themselves, each with its layers. Never less than the old value.
    /*const int reservedCeiling = numVerticesPerLine * layersPerStem *
            std::max(numStemsToDraw + 1, 2 * mixxx::kMaxSupportedStems) * stripLength;*/

    // Worst case per pixel column: the premix composite (a rectangle per stem and
    // layer) and for every stem its layers plus the two halves of its volume shadow.
    const int stemsInColumn = mixxx::kMaxSupportedStems - 1;
    const int maxRectanglesPerColumn = stemsInColumn * layersPerStem +
            stemsInColumn * (layersPerStem + 2);
    const int reservedCeiling = numVerticesPerLine *
            std::max(maxRectanglesPerColumn, layersPerStem * (numStemsToDraw + 1)) *
            stripLength;

    geometry().setDrawingMode(Geometry::DrawingMode::Triangles);
    geometry().allocate(reservedCeiling);
    markDirtyGeometry();

    RGBAVertexUpdater vertexUpdater{
            geometry().vertexDataAs<Geometry::RGBAColoredPoint2D>()};

    /*const double maxSamplingRange = visualIncrementPerPixel / 2.0;*/
    const double maxSamplingRange = visualIncrementPerStrip / 2.0;

    // Helper: max waveform byte for a stem over the pixel window.
    // `stemIdx` is the 1-based stem number (1..4). The waveform data index is
    // stemIdx - 1; the stemInfo color index is stemIdx.
    auto stemMaxForWindow = [&](int stemIdx,
                                    int visualIndexStart,
                                    int visualIndexStop) -> uchar {
        const int dataIdx = stemIdx - 1;
        uchar u8max = 0;
        for (int chn = 0; chn < 2; ++chn) {
            for (int i = visualIndexStart + chn; i < visualIndexStop + chn; i += 2) {
                u8max = math_max(u8max, data[i].stems[dataIdx]);
            }
        }
        return u8max;
    };

    // Effective gain for a stem, factoring mute, volume, and selection.
    auto stemEffectiveGain = [&](int stemIdx) -> float {
        const bool isMuted = (m_pStemMute.size() > static_cast<size_t>(stemIdx))
                ? m_pStemMute[stemIdx]->toBool()
                : false;
        const float volume = (m_pStemGain.size() > static_cast<size_t>(stemIdx))
                ? static_cast<float>(m_pStemGain[stemIdx]->get())
                : 1.0f;
        const bool deselected = selectedStems && !(selectedStems & (1 << stemIdx));
        return (isMuted || deselected) ? 0.0f : volume;
    };

    // The part of a stem that a lower volume or a mute takes away: a darkened
    // shadow between the audible height and the height at full volume, so the
    // upcoming events stay visible. Drawn before (behind) the stem itself.
    auto addVolumeShadow = [&](int stemIdx,
                                   float fVisualIdx,
                                   float yCenter,
                                   int visualIndexStart,
                                   int visualIndexStop) {
        const bool deselected = selectedStems && !(selectedStems & (1 << stemIdx));
        const float effectiveGain = stemEffectiveGain(stemIdx);
        if (deselected || effectiveGain >= 1.0f) {
            return;
        }
        if (stemIdx < 0 || stemIdx >= static_cast<int>(stemInfo.size())) {
            return;
        }
        const uchar u8max = stemMaxForWindow(stemIdx, visualIndexStart, visualIndexStop);
        const float fullHeight = heightFactor * static_cast<float>(u8max);
        const float audibleHeight = fullHeight * effectiveGain;
        if (fullHeight - audibleHeight < kMinShadowHeight) {
            return;
        }
        const QColor shadowColor = stemInfo[stemIdx].getColor().darker(kShadowDarken);
        // above the center line
        vertexUpdater.addRectangle(
                {fVisualIdx - halfStripSize, yCenter - fullHeight},
                {fVisualIdx + halfStripSize, yCenter - audibleHeight},
                {shadowColor.redF(),
                        shadowColor.greenF(),
                        shadowColor.blueF(),
                        shadowColor.alphaF() * kShadowOpacity});
        if (!m_isSlipRenderer) {
            // below the center line
            vertexUpdater.addRectangle(
                    {fVisualIdx - halfStripSize, yCenter + audibleHeight},
                    {fVisualIdx + halfStripSize, yCenter + fullHeight},
                    {shadowColor.redF(),
                            shadowColor.greenF(),
                            shadowColor.blueF(),
                            shadowColor.alphaF() * kShadowOpacity});
        }
    };

    for (int visualIdx = 0; visualIdx < stripLength; ++visualIdx) {
        // Sample window for this pixel column, clamped to the valid range.
        const int visualFrameStart = std::lround(xVisualFrame - maxSamplingRange);
        const int visualFrameStop = std::lround(xVisualFrame + maxSamplingRange);
        const int visualIndexStart = std::max(visualFrameStart * 2, 0);
        const int visualIndexStop = std::min(
                std::max(visualFrameStop, visualFrameStart + 1) * 2,
                dataSize - 1);

        const float fVisualIdx = static_cast<float>(visualIdx) * invDevicePixelRatio;

        int stemLayer = 0; // strip index in split mode

        // -----------------------------------------------------------------
        // PREMIX COMPOSITE
        // Drawn in both split and combined modes (gated only by showPremix).
        // All four stem colors are drawn at the same center, each at its own
        // stem's height, so the translucent overlap produces the combined
        // multi-color look. No effectiveGain is applied here: muting a stem
        // dims the audio but does not collapse the premix overlay.
        // -----------------------------------------------------------------
        if (showPremix) {
            const float yCenter = m_splitStemTracks
                    ? halfBreadth  // strip 0 in split mode
                    : halfBreadth; // center in combined mode
            for (int stemIdx = 1; stemIdx < mixxx::kMaxSupportedStems; ++stemIdx) {
                const int colorIdx = stemIdx; // Case B: stemInfo[0] is premix
                if (colorIdx < 0 || colorIdx >= static_cast<int>(stemInfo.size())) {
                    continue;
                }
                const QColor stemColor = stemInfo[colorIdx].getColor();
                const float color_r = stemColor.redF();
                const float color_g = stemColor.greenF();
                const float color_b = stemColor.blueF();
                const float color_a_base = stemColor.alphaF();

                const uchar u8max =
                        stemMaxForWindow(stemIdx, visualIndexStart, visualIndexStop);
                const float h = heightFactor * static_cast<float>(u8max);

                for (int layerIdx = 0; layerIdx < 2; ++layerIdx) {
                    const float color_a =
                            color_a_base * (layerIdx ? m_opacity : m_outlineOpacity);
                    vertexUpdater.addRectangle(
                            {fVisualIdx - halfStripSize, yCenter - h},
                            {fVisualIdx + halfStripSize,
                                    yCenter + (m_isSlipRenderer ? 0.f : h)},
                            {color_r, color_g, color_b, color_a});
                }
            }
            if (m_splitStemTracks) {
                ++stemLayer;
            }
        }

        if (!m_splitStemTracks) {
            // -----------------------------------------------------------------
            // COMBINED MODE: draw the stems layered in stacking order on top of
            // the premix composite.
            // -----------------------------------------------------------------
            // The shadows of the stems that are not at full volume, behind all stems
            for (int stemIdx = 1; stemIdx < mixxx::kMaxSupportedStems; ++stemIdx) {
                addVolumeShadow(stemIdx,
                        fVisualIdx,
                        halfBreadth,
                        visualIndexStart,
                        visualIndexStop);
            }
            for (int stemIdx : std::as_const(m_stackOrder)) {
                if (stemIdx == 0) {
                    continue; // premix is not a reorderable stem
                }
                const int colorIdx = stemIdx; // Case B: stemInfo[0] is premix
                if (colorIdx < 0 || colorIdx >= static_cast<int>(stemInfo.size())) {
                    continue;
                }
                const QColor stemColor = stemInfo[colorIdx].getColor();
                const float color_r = stemColor.redF();
                const float color_g = stemColor.greenF();
                const float color_b = stemColor.blueF();
                const float color_a_base = stemColor.alphaF();

                const uchar u8max =
                        stemMaxForWindow(stemIdx, visualIndexStart, visualIndexStop);
                const float max = static_cast<float>(u8max);
                const float effectiveGain = stemEffectiveGain(stemIdx);
                const float h = heightFactor * (max * effectiveGain);

                for (int layerIdx = 0; layerIdx < 2; ++layerIdx) {
                    const float color_a =
                            color_a_base * (layerIdx ? m_opacity : m_outlineOpacity);
                    vertexUpdater.addRectangle(
                            {fVisualIdx - halfStripSize, halfBreadth - h},
                            {fVisualIdx + halfStripSize,
                                    halfBreadth + (m_isSlipRenderer ? 0.f : h)},
                            {color_r, color_g, color_b, color_a});
                }
            }
        } else {
            // -----------------------------------------------------------------
            // SPLIT MODE: each stem in its own strip (fixed order 1,2,3,4),
            // below the premix strip when showPremix is true.
            // -----------------------------------------------------------------
            for (int stemIdx = 1; stemIdx < mixxx::kMaxSupportedStems; ++stemIdx) {
                const int colorIdx = stemIdx; // Case B: stemInfo[0] is premix
                if (colorIdx < 0 || colorIdx >= static_cast<int>(stemInfo.size())) {
                    ++stemLayer; // keep strip alignment even if color missing
                    continue;
                }
                // The shadow of this stem in its own strip, behind the stem
                addVolumeShadow(stemIdx,
                        fVisualIdx,
                        stemLayer * stemBreadth + halfBreadth,
                        visualIndexStart,
                        visualIndexStop);
                const QColor stemColor = stemInfo[colorIdx].getColor();
                const float color_r = stemColor.redF();
                const float color_g = stemColor.greenF();
                const float color_b = stemColor.blueF();
                const float color_a_base = stemColor.alphaF();

                const uchar u8max =
                        stemMaxForWindow(stemIdx, visualIndexStart, visualIndexStop);
                const float max = static_cast<float>(u8max);
                const float effectiveGain = stemEffectiveGain(stemIdx);
                const float h = heightFactor * (max * effectiveGain);

                for (int layerIdx = 0; layerIdx < 2; ++layerIdx) {
                    const float color_a =
                            color_a_base * (layerIdx ? m_opacity : m_outlineOpacity);
                    vertexUpdater.addRectangle(
                            {fVisualIdx - halfStripSize,
                                    stemLayer * stemBreadth + halfBreadth - h},
                            {fVisualIdx + halfStripSize,
                                    stemLayer * stemBreadth + halfBreadth +
                                            (m_isSlipRenderer ? 0.f : h)},
                            {color_r, color_g, color_b, color_a});
                }
                ++stemLayer;
            }
        }
        /*xVisualFrame += visualIncrementPerPixel;*/
        xVisualFrame += visualIncrementPerStrip;
    }

    DEBUG_ASSERT(vertexUpdater.index() <= reservedCeiling);
    geometry().allocate(vertexUpdater.index());
    markDirtyMaterial();
    return true;
}

} // namespace allshader
