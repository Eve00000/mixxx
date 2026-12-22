#include "waveform/renderers/waveformrendertrackinfobase.h"

#include "moc_waveformrendertrackinfobase.cpp"
#include "waveform/renderers/waveformwidgetrenderer.h"

WaveformRenderTrackInfoBase::WaveformRenderTrackInfoBase(
        WaveformWidgetRenderer* pWaveformWidgetRenderer,
        bool updateImmediately)
        : WaveformRendererAbstract(pWaveformWidgetRenderer),
          m_updateImmediately(updateImmediately) {
}

void WaveformRenderTrackInfoBase::setup(const QDomNode& node, const SkinContext& context) {
    Q_UNUSED(node);
    Q_UNUSED(context);
}

void WaveformRenderTrackInfoBase::onSetTrack() {
    if (m_updateImmediately) {
        updateKeyTextures();
    }
}

void WaveformRenderTrackInfoBase::onResize() {
    if (m_updateImmediately) {
        updateKeyTextures();
    }
}
