#include "engine/channels/enginedeck.h"

#include <QStringView>

#include "control/controlpushbutton.h"
#include "effects/effectsmanager.h"
#include "engine/controls/bpmcontrol.h"
#include "engine/effects/engineeffectsmanager.h"
#include "engine/effects/groupfeaturestate.h"
#include "engine/enginebuffer.h"
#include "engine/enginepregain.h"
#include "engine/enginevumeter.h"
#include "moc_enginedeck.cpp"
#include "track/track.h"
#include "util/assert.h"
#include "util/sample.h"

EngineDeck::EngineDeck(
        const ChannelHandleAndGroup& handleGroup,
        UserSettingsPointer pConfig,
        EngineMixer* pMixingEngine,
        EffectsManager* pEffectsManager,
        EngineChannel::ChannelOrientation defaultOrientation,
        bool primaryDeck)
        : EngineChannel(handleGroup, defaultOrientation, pEffectsManager,
                  /*isTalkoverChannel*/ false,
                  primaryDeck),
          m_pConfig(pConfig),
#ifdef __STEM__
          m_stemClonedState(false),
          m_activeStemCount(0),
#endif
          m_pInputConfigured(new ControlObject(ConfigKey(getGroup(), "input_configured"))),
          m_pPassing(new ControlPushButton(ConfigKey(getGroup(), "passthrough"))) {
    m_pInputConfigured->setReadOnly();
    // Set up passthrough utilities and fields
    m_pPassing->setButtonMode(mixxx::control::ButtonMode::PowerWindow);
    m_bPassthroughIsActive = false;
    m_bPassthroughWasActive = false;

    // Ensure that input is configured before enabling passthrough
    m_pPassing->connectValueChangeRequest(
            this,
            &EngineDeck::slotPassthroughChangeRequest,
            Qt::DirectConnection);

    m_pPregain = new EnginePregain(getGroup());
    m_pBuffer = new EngineBuffer(getGroup(),
            pConfig,
            this,
            pMixingEngine,
#ifdef __STEM__
            primaryDeck ? mixxx::audio::ChannelCount::stem()
                        : mixxx::audio::ChannelCount::stereo()

#else
            mixxx::audio::ChannelCount::stereo()
#endif
    );

#ifdef __STEM__
    if (!primaryDeck) {
        return;
    }

    const ConfigKey key(getGroup(), QStringLiteral("stem_controls_expanded"));
    if (ControlObject::getControl(key, ControlFlag::AllowMissingOrInvalid)) {
        // CO already exists
    } else {
        m_pStemControlsExpanded = std::make_unique<ControlPushButton>(key, /*bPersist*/ true);
        m_pStemControlsExpanded->setButtonMode(mixxx::control::ButtonMode::Toggle);
        m_pStemControlsExpanded->setDefaultValue(1.0);
        m_pStemControlsExpanded->set(1.0);
    }

    connect(m_pBuffer, &EngineBuffer::trackLoaded, this, &EngineDeck::slotTrackLoaded);

    m_pStemCount = std::make_unique<ControlObject>(ConfigKey(getGroup(), "stem_count"));
    m_pStemCount->setReadOnly();

    m_stemGain.reserve(mixxx::kMaxSupportedStems);
    m_stemMute.reserve(mixxx::kMaxSupportedStems);
    m_stemVuMeter.reserve(mixxx::kMaxSupportedStems);
    for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; stemIdx++) {
        m_stemGain.emplace_back(std::make_unique<ControlPotmeter>(
                ConfigKey(getGroupForStem(getGroup(), stemIdx), QStringLiteral("volume"))));
        // The default value is ignored and override with the medium value by
        // ControlPotmeter. This is likely a bug but fixing might have a
        // disruptive impact, so setting the default explicitly
        m_stemGain.back()->set(1.0);
        m_stemGain.back()->setDefaultValue(1.0);
        auto pMuteButton = std::make_unique<ControlPushButton>(
                ConfigKey(getGroupForStem(getGroup(), stemIdx), QStringLiteral("mute")));
        pMuteButton->setButtonMode(mixxx::control::ButtonMode::PowerWindow);
        m_stemMute.push_back(std::move(pMuteButton));
        m_stemVuMeter.emplace_back(std::make_unique<EngineVuMeter>(
                getGroupForStem(getGroup(), stemIdx), QString(), false));
    }
    connect(m_stemMute[0].get(),
            &ControlPushButton::valueChanged,
            this,
            &EngineDeck::slotPremixMuteToggled);
#endif
}

#ifdef __STEM__

void EngineDeck::ensureSkinControls() {
    if (!m_pShowOriginalPremixProxy) {
        m_pShowOriginalPremixProxy = std::make_unique<PollingControlProxy>(
                "[Skin]", "show_original_premix", ControlFlag::AllowMissingOrInvalid);
    }

    if (!m_pPremixToggleModeProxy) {
        m_pPremixToggleModeProxy = std::make_unique<PollingControlProxy>(
                "[Skin]", "stem_premix_toggle_mode", ControlFlag::AllowMissingOrInvalid);
    }
}

bool EngineDeck::isPremixVisible() const {
    return m_pShowOriginalPremixProxy &&
            m_pShowOriginalPremixProxy->toBool();
    qDebug() << "isPremixVisible: " << m_pShowOriginalPremixProxy->toBool();
}

bool EngineDeck::isToggleModeEnabled() const {
    return m_pPremixToggleModeProxy &&
            m_pPremixToggleModeProxy->toBool();
    qDebug() << "isToggleModeEnabled: " << m_pPremixToggleModeProxy->toBool();
}

void EngineDeck::applyStemMode(bool premixActive) {
    const bool premixVisible = isPremixVisible();

    if (!premixVisible) {
        // premix hidden -> always stems only
        m_stemMute[0]->forceSet(1.0);
        for (size_t i = 1; i < m_stemMute.size(); ++i) {
            m_stemMute[i]->forceSet(0.0);
        }
        return;
    }

    if (premixActive) {
        // premix ON
        m_stemMute[0]->forceSet(0.0);
        m_stemGain[0]->forceSet(1.0);

        for (size_t i = 1; i < m_stemMute.size(); ++i) {
            m_stemMute[i]->forceSet(1.0);
        }
    } else {
        // stems ON
        m_stemMute[0]->forceSet(1.0);

        for (size_t i = 1; i < m_stemMute.size(); ++i) {
            m_stemMute[i]->forceSet(0.0);
        }
    }
}

void EngineDeck::slotPremixMuteToggled(double value) {
    ensureSkinControls();

    const bool premixVisible = isPremixVisible();
    const bool toggleMode = isToggleModeEnabled();

    // if premix not visible ? only mute premix, no switching
    if (!premixVisible) {
        m_stemMute[0]->set(value > 0 ? 1.0 : 0.0);
        m_stemGain[0]->forceSet(1.0);
        return;
    }

    // if toggle mode disabled ? behave like simple mute
    if (!toggleMode) {
        m_stemMute[0]->set(value > 0 ? 1.0 : 0.0);
        m_stemGain[0]->forceSet(1.0);
        return;
    }

    const bool premixActive = (value <= 0.0);
    applyStemMode(premixActive);
}

// void EngineDeck::slotTrackLoaded(TrackPointer pNewTrack,
//         TrackPointer) {
//     VERIFY_OR_DEBUG_ASSERT(m_pStemCount) {
//         return;
//     }
//     ensureSkinControls();
//     const bool premixActive = isPremixVisible();
//
//     if (m_pConfig->getValue(
//                 ConfigKey("[Mixer Profile]", "stem_auto_reset"), true) &&
//             !m_stemClonedState) {
//         for (int i = 0; i < mixxx::kMaxSupportedStems; ++i) {
//             m_stemGain[i]->set(1.0);
//         }
//
//         applyStemMode(premixActive);
//     }
//
//     m_stemClonedState = false;
//
//     if (pNewTrack) {
//         m_pStemCount->forceSet(pNewTrack->getStemInfo().size());
//     } else {
//         m_pStemCount->forceSet(0);
//     }
// }

void EngineDeck::slotTrackLoaded(TrackPointer pNewTrack, TrackPointer) {
    VERIFY_OR_DEBUG_ASSERT(m_pStemCount) {
        return;
    }
    ensureSkinControls();

    if (m_pConfig->getValue(
                ConfigKey("[Mixer Profile]", "stem_auto_reset"), true) &&
            !m_stemClonedState) {
        for (int i = 0; i < mixxx::kMaxSupportedStems; ++i) {
            m_stemGain[i]->set(1.0);
        }
        // Always start with premix-only playback on a freshly loaded track.
        applyStemMode(/* premixActive = */ true);
    }
    m_stemClonedState = false;

    if (pNewTrack) {
        m_pStemCount->forceSet(pNewTrack->getStemInfo().size());
    } else {
        m_pStemCount->forceSet(0);
    }
}

#endif

EngineDeck::~EngineDeck() {
    delete m_pPassing;
    delete m_pBuffer;
    delete m_pPregain;
}

#ifdef __STEM__
void EngineDeck::addStemHandle(const ChannelHandleAndGroup& stemHandleGroup) {
    m_stems.emplace_back(ChannelHandleAndGroup(stemHandleGroup.handle(), stemHandleGroup.name()));
    m_stemsGainCache.push_back(CSAMPLE_GAIN_ONE);
    if (m_pEffectsManager != nullptr) {
        m_pEffectsManager->registerInputChannel(stemHandleGroup);
    }
}

void EngineDeck::processStem(CSAMPLE* pOut, const std::size_t bufferSize) {
    mixxx::audio::ChannelCount chCount = m_pBuffer->getChannelCount();
    unsigned int stemCount = chCount / mixxx::kEngineChannelOutputCount;
    VERIFY_OR_DEBUG_ASSERT(stemCount <= m_stems.size() &&
            stemCount <= m_stemVuMeter.size() && stemCount <= m_stemMute.size() &&
            stemCount <= m_stemGain.size()) {
        // Cannot mix the stems without their controls, output silence.
        m_activeStemCount = 0;
        SampleUtil::clear(pOut, bufferSize);
        return;
    };
    SINT numFrames = bufferSize / mixxx::kEngineChannelOutputCount;
    std::size_t allChannelBufferSize = bufferSize * stemCount;
    if (m_stemBuffer.size() < static_cast<SINT>(allChannelBufferSize)) {
        m_stemBuffer = mixxx::SampleBuffer(allChannelBufferSize);
    }
    m_pBuffer->process(m_stemBuffer.data(), allChannelBufferSize);

    // Fix TailingStemFX - begin
    m_pPregain->setSpeedAndScratching(m_pBuffer->getSpeed(), m_pBuffer->getScratching());
    // Apply pregain to the dry stems before the stem quick FX, so effect
    // tails can ring out when the deck stops.
    m_pPregain->process(m_stemBuffer.data(), allChannelBufferSize);
    // Fix TailingStemFX - end
    CSAMPLE* pIn = m_stemBuffer.data();

    // TODO(XXX): process stem DSP

    EngineEffectsManager* pEngineEffectsManager = m_pEffectsManager->getEngineEffectsManager();

    VERIFY_OR_DEBUG_ASSERT(pEngineEffectsManager != nullptr) {
        // If we don't have an engine manager to mix the stem together, we mixed
        // the multi channel into stereo and return early.
        SampleUtil::mixMultichannelToStereo(pOut, pIn, numFrames, chCount);
        return;
    }

    // We will now mix each stem (stereo channel) into a single "output"
    // stereo channel. In order to mix the steam, we will use the engine
    // effect manager so we can also apply the individual stem quick FX
    GroupFeatureState featureState;
    collectFeatures(&featureState);
    // for (std::size_t stemIdx = 0; stemIdx < stemCount;
    for (unsigned int stemIdx = 0; stemIdx < stemCount;
            stemIdx++) {
        int chOffset = stemIdx * mixxx::audio::ChannelCount::stereo();
        float stemGain = m_stemMute[stemIdx]->toBool()
                ? 0.0f
                : static_cast<float>(m_stemGain[stemIdx]->get());
        // Extract the stem frames into the output buffer (LR......LR...... -> LRLR)
        SampleUtil::copyOneStereoFromMulti(
                pOut,
                pIn,
                numFrames,
                chCount,
                chOffset);
        // Ramp the gain to avoid clicks when stem volume or mute is changed.
        SampleUtil::applyRampingGain(
                pOut, m_stemsGainCache[stemIdx], stemGain, bufferSize);
        // We cache the current gain so we can use it to fade the frame on
        // next iteration. Without this, (e.g using a static "previous"
        // gain) gain changes will yield to audio cracks.
        m_stemsGainCache[stemIdx] = stemGain;

        m_stemVuMeter[stemIdx]->process(pOut, bufferSize);

        // Put back the stem frames into the steam buffer (LRLR -> LR......LR......)
        SampleUtil::insertStereoToMulti(
                pIn,
                pOut,
                numFrames,
                chCount,
                chOffset);
    }

    // Mixxx all the stem tracks together into the dry deck output. This is
    // used for the VU meter, the deck output and as a fallback in the mixing
    // passes; ChannelMixer rebuilds the post-fader mix from the single stems.
    SampleUtil::mixMultichannelToStereo(pOut, pIn, numFrames, chCount);

    m_activeStemCount = static_cast<int>(stemCount);
}

void EngineDeck::cloneStemState(const EngineDeck* deckToClone) {
    VERIFY_OR_DEBUG_ASSERT(deckToClone) {
        return;
    }
    // Sampler and preview decks don't have stem controls
    if (!isPrimaryDeck() || !deckToClone->isPrimaryDeck()) {
        return;
    }
    VERIFY_OR_DEBUG_ASSERT(m_stemGain.size() == mixxx::kMaxSupportedStems &&
            m_stemMute.size() == mixxx::kMaxSupportedStems &&
            deckToClone->m_stemGain.size() == mixxx::kMaxSupportedStems &&
            deckToClone->m_stemMute.size() == mixxx::kMaxSupportedStems) {
        return;
    }
    for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; stemIdx++) {
        m_stemGain[stemIdx]->set(deckToClone->m_stemGain[stemIdx]->get());
        m_stemMute[stemIdx]->set(deckToClone->m_stemMute[stemIdx]->get());
    }
}

ChannelHandle EngineDeck::subChannelHandle(int index) const {
    VERIFY_OR_DEBUG_ASSERT(index >= 0 && index < static_cast<int>(m_stems.size())) {
        return m_group.handle();
    }
    return m_stems[index].handle();
}

void EngineDeck::copySubChannel(CSAMPLE* pDest, int index, std::size_t numSamples) const {
    VERIFY_OR_DEBUG_ASSERT(index >= 0 && index < m_activeStemCount) {
        return;
    }
    const auto numFrames = static_cast<SINT>(numSamples / mixxx::kEngineChannelOutputCount);
    SampleUtil::copyOneStereoFromMulti(pDest,
            m_stemBuffer.data(),
            numFrames,
            m_pBuffer->getChannelCount(),
            index * mixxx::audio::ChannelCount::stereo());
}
#endif

// void EngineDeck::process(CSAMPLE* pOut, const std::size_t bufferSize) {
//     // Feed the incoming audio through if passthrough is active
//     const CSAMPLE* sampleBuffer = m_sampleBuffer; // save pointer on stack
//     if (isPassthroughActive() && sampleBuffer) {
//         SampleUtil::copy(pOut, sampleBuffer, bufferSize);
//         m_bPassthroughWasActive = true;
//         m_sampleBuffer = nullptr;
//         m_pPregain->setSpeedAndScratching(1, false);
//     } else {
//         // If passthrough is no longer enabled, zero out the buffer
//         if (m_bPassthroughWasActive) {
//             SampleUtil::clear(pOut, bufferSize);
//             m_bPassthroughWasActive = false;
//             return;
//         }
//
// #ifdef __STEM__
//         // Process the raw audio
//         if (m_pBuffer->getChannelCount() <= mixxx::kEngineChannelOutputCount) {
//             // Process a single mono or stereo channel
// #endif
//             m_pBuffer->process(pOut, bufferSize);
// #ifdef __STEM__
//         } else {
//             // Process multiple stereo channels (stems) and mix them together
//             processStem(pOut, bufferSize);
//         }
// #endif
//         m_pPregain->setSpeedAndScratching(m_pBuffer->getSpeed(), m_pBuffer->getScratching());
//         m_bPassthroughWasActive = false;
//     }
//
//     // Apply pregain
//     m_pPregain->process(pOut, bufferSize);
//
//     EngineEffectsManager* pEngineEffectsManager = m_pEffectsManager->getEngineEffectsManager();
//     if (pEngineEffectsManager != nullptr) {
//         pEngineEffectsManager->processPreFaderInPlace(m_group.handle(),
//                 m_pEffectsManager->getMainHandle(),
//                 pOut,
//                 bufferSize,
//                 mixxx::audio::SampleRate::fromDouble(m_sampleRate.get()));
//     }
//
//     // Update VU meter
//     m_vuMeter.process(pOut, bufferSize);
// }

void EngineDeck::process(CSAMPLE* pOut, const std::size_t bufferSize) {
#ifdef __STEM__
    // processStem() sets this to the number of stems it has prepared for
    // ChannelMixer. Reset it here so that ChannelMixer does not pick up stale
    // sub-channel data when the stem path is not used this callback, e.g. while
    // passthrough is active or when playing a regular stereo track.
    m_activeStemCount = 0;
#endif
    // Feed the incoming audio through if passthrough is active
    const CSAMPLE* sampleBuffer = m_sampleBuffer; // save pointer on stack
    if (isPassthroughActive() && sampleBuffer) {
        SampleUtil::copy(pOut, sampleBuffer, bufferSize);
        m_bPassthroughWasActive = true;
        m_sampleBuffer = nullptr;
        m_pPregain->setSpeedAndScratching(1, false);
        // Apply pregain
        m_pPregain->process(pOut, bufferSize);
    } else {
        // If passthrough is no longer enabled, zero out the buffer
        if (m_bPassthroughWasActive) {
            SampleUtil::clear(pOut, bufferSize);
            m_bPassthroughWasActive = false;
            return;
        }

#ifdef __STEM__
        if (m_pBuffer->getChannelCount() > mixxx::kEngineChannelOutputCount) {
            // Process multiple stereo channels (stems) and mix them together.
            // Pregain is applied to the dry stems inside processStem(), before
            // the stem quick FX, so effect tails can ring out when the deck
            // stops (pregain fades to silence at speed 0).
            processStem(pOut, bufferSize);
        } else
#endif
        {
            // Process a single mono or stereo channel
            m_pBuffer->process(pOut, bufferSize);
            m_pPregain->setSpeedAndScratching(
                    m_pBuffer->getSpeed(), m_pBuffer->getScratching());
            // Apply pregain
            m_pPregain->process(pOut, bufferSize);
        }
        m_bPassthroughWasActive = false;
    }

    EngineEffectsManager* pEngineEffectsManager = m_pEffectsManager->getEngineEffectsManager();
    if (pEngineEffectsManager != nullptr) {
#ifdef __STEM__
        // The equalizer of a stem deck is applied by ChannelMixer on the
        // post-fader mix together with the other deck effects, because the
        // downmix produced here is rebuilt there from the single stems
        // (see issue #16718).
        if (m_activeStemCount == 0)
#endif
        {
            pEngineEffectsManager->processPreFaderInPlace(m_group.handle(),
                    m_pEffectsManager->getMainHandle(),
                    pOut,
                    bufferSize,
                    mixxx::audio::SampleRate::fromDouble(m_sampleRate.get()));
        }
    }

    // Update VU meter
    m_vuMeter.process(pOut, bufferSize);
}

void EngineDeck::collectFeatures(GroupFeatureState* pGroupFeatures) const {
    m_pBuffer->collectFeatures(pGroupFeatures);
    m_vuMeter.collectFeatures(pGroupFeatures);
    m_pPregain->collectFeatures(pGroupFeatures);
}

void EngineDeck::postProcessLocalBpm() {
    m_pBuffer->postProcessLocalBpm();
}

void EngineDeck::postProcess(const std::size_t bufferSize) {
    m_pBuffer->postProcess(bufferSize);
}

EngineBuffer* EngineDeck::getEngineBuffer() {
    return m_pBuffer;
}

EngineChannel::ActiveState EngineDeck::updateActiveState() {
    bool active = false;
    if (m_bPassthroughWasActive && !m_bPassthroughIsActive) {
        active = true;
    } else {
        active = m_pBuffer->isTrackLoaded() || isPassthroughActive();
    }

    if (active) {
        m_active = true;
        return ActiveState::Active;
    }
    if (m_active) {
        m_vuMeter.reset();
#ifdef __STEM__
        for (auto& stemVuMeter : m_stemVuMeter) {
            stemVuMeter->reset();
        }
#endif
        m_active = false;
        return ActiveState::WasActive;
    }
    return ActiveState::Inactive;
}

void EngineDeck::receiveBuffer(
        const AudioInput&, const CSAMPLE* pBuffer, unsigned int) {
    // Skip receiving audio input if passthrough is not active
    if (!m_bPassthroughIsActive) {
        m_sampleBuffer = nullptr;
        return;
    } else {
        m_sampleBuffer = pBuffer;
    }
}

void EngineDeck::onInputConfigured(const AudioInput& input) {
    if (input.getType() != AudioPathType::VinylControl) {
        // This is an error!
        qDebug() << "WARNING: EngineDeck connected to AudioInput for a non-vinylcontrol type!";
        return;
    }
    m_pInputConfigured->forceSet(1.0);
    m_sampleBuffer = nullptr;
}

void EngineDeck::onInputUnconfigured(const AudioInput& input) {
    if (input.getType() != AudioPathType::VinylControl) {
        // This is an error!
        qDebug() << "WARNING: EngineDeck connected to AudioInput for a non-vinylcontrol type!";
        return;
    }
    m_pInputConfigured->forceSet(0.0);
    m_sampleBuffer = nullptr;
}

bool EngineDeck::isPassthroughActive() const {
    return (m_bPassthroughIsActive && m_sampleBuffer);
}

void EngineDeck::slotPassthroughToggle(double v) {
    m_bPassthroughIsActive = v > 0;
}

void EngineDeck::slotPassthroughChangeRequest(double v) {
    if (v <= 0 || m_pInputConfigured->get() > 0) {
        m_pPassing->setAndConfirm(v);

        // Pass confirmed value to slotPassthroughToggle. We cannot use the
        // valueChanged signal for this, because the change originates from the
        // same ControlObject instance.
        slotPassthroughToggle(v);
    } else {
        emit noPassthroughInputConfigured();
    }
}

#ifdef __STEM__
// static
QString EngineDeck::getGroupForStem(QStringView deckGroup, int stemIdx) {
    // DEBUG_ASSERT(deckGroup.endsWith(QChar(']')) && stemIdx < 4);
    DEBUG_ASSERT(deckGroup.endsWith(QChar(']')) && stemIdx < 5);
    return deckGroup.chopped(1) + QStringLiteral("_Stem") + QChar('1' + stemIdx) + QChar(']');
}
#endif
