/*
 * Copyright (C) 2020 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <mutex>
#include <vector>
#include <cutils/properties.h>
#include <log/log.h>
#include "talsa.h"
#include "debug.h"

namespace android {
namespace hardware {
namespace audio {
namespace CPP_VERSION {
namespace implementation {
namespace talsa {

namespace {

struct mixer *gMixer0 = nullptr;
int gMixerRefcounter0 = 0;
std::mutex gMixerMutex;
PcmPeriodSettings gPcmPeriodSettings;
unsigned gPcmHostLatencyMs;

// The emulator card always has these controls; the MT6797/MT6351 card does
// not, so every lookup must tolerate NULL (mixer_ctl_get_num_values(NULL)
// dereferences the control and used to crash audioserver on first stream).
//
// Write all values in one SNDRV_CTL_ELEM_WRITE.  The MT6351 volume controls
// come out of reset with raw 0x1f in a 0..0x12 field; the per-index tinyalsa
// setter reads the pair, replaces one channel and writes the other one back,
// and snd_soc_put_volsw rejects the still-invalid channel.  An array write
// replaces both channels atomically and is also what the stereo DAPM route
// switches want.
void mixerSetValueAll(struct mixer_ctl *ctl, int value) {
    if (!ctl) return;
    const unsigned int n = mixer_ctl_get_num_values(ctl);
    if (n == 0) return;

    // tinyalsa copies sizeof(ev.value.integer.value[0]) bytes per element,
    // i.e. sizeof(long), so the array must be long[] even though the value
    // itself is an int.
    std::vector<long> values(n, value);
    if (::mixer_ctl_set_array(ctl, values.data(), n) == 0) return;

    // Old/odd controls that do not accept the array form.
    for (unsigned int i = 0; i < n; i++) {
        ::mixer_ctl_set_value(ctl, i, value);
    }
}

void mixerSetPercentAll(struct mixer_ctl *ctl, int percent) {
    if (!ctl) return;
    const int min = ::mixer_ctl_get_range_min(ctl);
    const int max = ::mixer_ctl_get_range_max(ctl);
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (max <= min) {
        mixerSetValueAll(ctl, min);
        return;
    }
    mixerSetValueAll(ctl, min + (max - min) * percent / 100);
}

void mixerSetEnumByName(struct mixer *mixer, const char *name, const char *value) {
    struct mixer_ctl *ctl = ::mixer_get_ctl_by_name(mixer, name);
    if (ctl) ::mixer_ctl_set_enum_by_string(ctl, value);
}

void mixerSetBoolByName(struct mixer *mixer, const char *name, int value) {
    struct mixer_ctl *ctl = ::mixer_get_ctl_by_name(mixer, name);
    if (ctl) mixerSetValueAll(ctl, value);
}

static int mixerGetIntByName(struct mixer *mixer, const char *name, int def) {
    struct mixer_ctl *ctl = ::mixer_get_ctl_by_name(mixer, name);
    if (!ctl) return def;
    return ::mixer_ctl_get_value(ctl, 0);
}

// MT6797 AFE interconnect + MT6351 codec defaults.  The five AFE switches are
// volatile: they are reset by DAPM and by a codec/AFE module reload, so they
// must be programmed on every mixer open, not just once at mixer creation.
// With the stripped machine module DAPM does not close the FE->BE path to
// "Primary Codec", hence the explicit DL1/UL1 connections.
void mixerApplyNikelCommon(struct mixer *mixer) {
    // Codec output.  The MT6351 gains are 0..0x12 (-10..+8 dB, inverted
    // register field); 50% is about -1 dB.
    mixerSetPercentAll(::mixer_get_ctl_by_name(mixer, "Headphone Volume"), 50);
    mixerSetPercentAll(::mixer_get_ctl_by_name(mixer, "Lineout Volume"), 50);
    mixerSetPercentAll(::mixer_get_ctl_by_name(mixer, "Handset Volume"), 50);
    mixerSetPercentAll(::mixer_get_ctl_by_name(mixer, "PGA Volume"), 100);

    mixerSetEnumByName(mixer, "DAC In Mux", "Normal Path");
    mixerSetEnumByName(mixer, "AIF Out Mux", "Normal Path");

    // DL1 (PCM 0) -> ADDA playback.
    mixerSetBoolByName(mixer, "ADDA_DL_CH1 DL1_CH1", 1);
    mixerSetBoolByName(mixer, "ADDA_DL_CH2 DL1_CH1", 1);
    mixerSetBoolByName(mixer, "ADDA_DL_CH2 DL1_CH2", 1);

    // ADDA capture -> UL1 (PCM 3).
    mixerSetBoolByName(mixer, "UL1_CH1 ADDA_UL_CH1", 1);
    mixerSetBoolByName(mixer, "UL1_CH2 ADDA_UL_CH2", 1);
}

void mixerApplyNikelPlayback(struct mixer *mixer, bool headphone) {
    const int jack = mixerGetIntByName(mixer, "Headphone Jack",
                                       headphone ? 1 : 0);
    // The loudspeaker is an AW8736 amplifier behind LINEOUT L (GPIO71,
    // three enable pulses = 0.8 W mode), not the HPL/HPR "LoudSPK" mux.
    // The jack uses the real headphone buffers.
    if (jack > 0) {
        mixerSetEnumByName(mixer, "LOL Mux", "Open");
        mixerSetBoolByName(mixer, "Speaker Switch", 0);
        mixerSetEnumByName(mixer, "HPL Mux", "Audio Playback");
        mixerSetEnumByName(mixer, "HPR Mux", "Audio Playback");
    } else {
        mixerSetEnumByName(mixer, "LOL Mux", "Playback");
        mixerSetBoolByName(mixer, "Speaker Switch", 1);
        mixerSetEnumByName(mixer, "HPL Mux", "Open");
        mixerSetEnumByName(mixer, "HPR Mux", "Open");
    }
}

void mixerApplyNikelCapture(struct mixer *mixer) {
    // Built-in mic: AIN0 (left, bottom mic) and AIN2 (right) through the
    // preamplifiers.  ADC L/R must select the *preamplifier* output; with
    // "AIN0" the PGA is bypassed and capture is ~47 dB too low.
    mixerSetEnumByName(mixer, "ADC L Mux", "Left Preamplifier");
    mixerSetEnumByName(mixer, "ADC R Mux", "Right Preamplifier");
    mixerSetEnumByName(mixer, "PGA L Mux", "AIN0");
    mixerSetEnumByName(mixer, "PGA R Mux", "AIN2");
}

struct mixer *mixerGetOrOpenImpl(const unsigned card,
                                 struct mixer *&gMixer,
                                 int &refcounter) {
    if (!gMixer) {
        struct mixer *mixer = ::mixer_open(card);
        if (!mixer) {
            return FAILURE(nullptr);
        }

        mixerSetPercentAll(::mixer_get_ctl_by_name(mixer, "Master Playback Volume"), 100);
        mixerSetPercentAll(::mixer_get_ctl_by_name(mixer, "Capture Volume"), 100);

        mixerSetValueAll(::mixer_get_ctl_by_name(mixer, "Master Playback Switch"), 1);
        mixerSetValueAll(::mixer_get_ctl_by_name(mixer, "Capture Switch"), 1);

        // MT6797/MT6351 (nikel) defaults are applied on every Mixer
        // construction (see mixerApplyNikelDefaults) so the volatile AFE
        // routes survive stream close/reopen and a module reload.

        gMixer = mixer;
    }

    ++refcounter;
    return gMixer;
}

struct mixer *mixerGetOrOpen(const unsigned card) {
    std::lock_guard<std::mutex> guard(gMixerMutex);

    switch (card) {
    case 0:  return mixerGetOrOpenImpl(card, gMixer0, gMixerRefcounter0);
    default: return FAILURE(nullptr);
    }
}

bool mixerUnrefImpl(struct mixer *mixer, struct mixer *&gMixer, int &refcounter) {
    if (mixer == gMixer) {
        if (0 == --refcounter) {
            ::mixer_close(mixer);
            gMixer = nullptr;
        }
        return true;
    } else {
        return false;
    }
}

bool mixerUnref(struct mixer *mixer) {
    std::lock_guard<std::mutex> guard(gMixerMutex);

    return mixerUnrefImpl(mixer, gMixer0, gMixerRefcounter0);
}

unsigned readUnsignedProperty(const char *propName, const unsigned defaultValue) {
    char propValue[PROPERTY_VALUE_MAX];

    if (property_get(propName, propValue, nullptr) < 0) {
        return defaultValue;
    }

    unsigned value;
    return (sscanf(propValue, "%u", &value) == 1) ? value : defaultValue;
}
}  // namespace

void Mixer::setOutputRoute(bool headphone) {
    if (!mMixer) return;
    // Re-apply after pcm_open(): DAPM may have rewritten the AFE
    // interconnect controls while powering the stream.
    mixerApplyNikelCommon(mMixer);
    mixerApplyNikelPlayback(mMixer, headphone);
}

void Mixer::setInputRoute() {
    if (!mMixer) return;
    // Re-apply after pcm_open() for the capture direction.  Do not touch
    // HPL/HPR here: a playback stream may be active on the jack.
    mixerApplyNikelCommon(mMixer);
    mixerApplyNikelCapture(mMixer);
}

void init() {
    gPcmPeriodSettings.periodCount =
        readUnsignedProperty("ro.hardware.audio.tinyalsa.period_count", 4);

    gPcmPeriodSettings.periodSizeMultiplier =
        readUnsignedProperty("ro.hardware.audio.tinyalsa.period_size_multiplier", 1);

    gPcmHostLatencyMs =
        readUnsignedProperty("ro.hardware.audio.tinyalsa.host_latency_ms", 0);
}

PcmPeriodSettings pcmGetPcmPeriodSettings() {
    return gPcmPeriodSettings;
}

unsigned pcmGetHostLatencyMs() {
    return gPcmHostLatencyMs;
}

void PcmDeleter::operator()(pcm_t *x) const {
    LOG_ALWAYS_FATAL_IF(::pcm_close(x) != 0);
};

PcmPtr pcmOpen(const unsigned int dev,
               const unsigned int card,
               const unsigned int nChannels,
               const size_t sampleRateHz,
               const size_t frameCount,
               const bool isOut) {
    const PcmPeriodSettings periodSettings = pcmGetPcmPeriodSettings();

    struct pcm_config pcm_config;
    memset(&pcm_config, 0, sizeof(pcm_config));

    pcm_config.channels = nChannels;
    pcm_config.rate = sampleRateHz;
    // Approx interrupts per buffer
    pcm_config.period_count = periodSettings.periodCount;
    // Approx frames between interrupts
    pcm_config.period_size =
        periodSettings.periodSizeMultiplier * frameCount / periodSettings.periodCount;
    pcm_config.format = PCM_FORMAT_S16_LE;
    if (isOut) {
        pcm_config.start_threshold = pcm_config.period_size * (pcm_config.period_count - 1);
        pcm_config.stop_threshold = pcm_config.period_size * pcm_config.period_count;
    }

    pcm_t *pcmRaw = ::pcm_open(dev, card,
                               (isOut ? PCM_OUT : PCM_IN) | PCM_MONOTONIC,
                               &pcm_config);
    if (!pcmRaw) {
        ALOGE("%s:%d pcm_open returned nullptr for nChannels=%u sampleRateHz=%zu "
              "period_count=%d period_size=%d isOut=%d", __func__, __LINE__,
              nChannels, sampleRateHz, pcm_config.period_count, pcm_config.period_size, isOut);
        return FAILURE(nullptr);
    }

    PcmPtr pcm(pcmRaw);
    if (!::pcm_is_ready(pcmRaw)) {
        ALOGE("%s:%d pcm_open failed for nChannels=%u sampleRateHz=%zu "
              "period_count=%d period_size=%d isOut=%d with %s", __func__, __LINE__,
              nChannels, sampleRateHz, pcm_config.period_count, pcm_config.period_size, isOut,
              ::pcm_get_error(pcmRaw));
        return FAILURE(nullptr);
    }

    if (const int err = ::pcm_prepare(pcmRaw)) {
        ALOGE("%s:%d pcm_prepare failed for nChannels=%u sampleRateHz=%zu "
              "period_count=%d period_size=%d isOut=%d with %s (%d)", __func__, __LINE__,
              nChannels, sampleRateHz, pcm_config.period_count, pcm_config.period_size, isOut,
              ::pcm_get_error(pcmRaw), err);
        return FAILURE(nullptr);
    }

    return pcm;
}

int pcmRead(pcm_t *pcm, void *data, const int szBytes,
             const unsigned int frameSize) {
    LOG_ALWAYS_FATAL_IF(frameSize == 0);
    LOG_ALWAYS_FATAL_IF(szBytes < 0, "szBytes=%d", szBytes);
    LOG_ALWAYS_FATAL_IF((szBytes % frameSize) != 0, "szBytes=%d frameSize=%u",
                        szBytes, frameSize);
    if (!pcm) {
        return FAILURE(-1);
    }

    const int szFrames = szBytes / frameSize;
    int tries = 3;
    while (true) {
        const int framesRead = ::pcm_readi(pcm, data, szFrames);
        if (framesRead > 0) {
            LOG_ALWAYS_FATAL_IF(framesRead > szFrames,
                                "framesRead=%d szFrames=%d szBytes=%u frameSize=%u",
                                framesRead, szFrames, szBytes, frameSize);
            return framesRead * frameSize;
        } else {
            --tries;
            switch (-framesRead) {
            case EIO:
            case EAGAIN:
                if (tries > 0) {
                    break;
                }
                [[fallthrough]];

            default:
                ALOGW("%s:%d pcm_readi failed with '%s' (%d)",
                      __func__, __LINE__, ::pcm_get_error(pcm), framesRead);
                return FAILURE(-1);
            }
        }
    }
}

int pcmWrite(pcm_t *pcm, const void *data, const int szBytes,
              const unsigned int frameSize) {
    LOG_ALWAYS_FATAL_IF(frameSize == 0);
    LOG_ALWAYS_FATAL_IF(szBytes < 0, "szBytes=%d", szBytes);
    LOG_ALWAYS_FATAL_IF((szBytes % frameSize) != 0, "szBytes=%d frameSize=%u",
                        szBytes, frameSize);
    if (!pcm) {
        return FAILURE(-1);
    }

    const int szFrames = szBytes / frameSize;
    int tries = 3;
    while (true) {
        const int framesWritten = ::pcm_writei(pcm, data, szFrames);
        if (framesWritten > 0) {
            LOG_ALWAYS_FATAL_IF(framesWritten > szFrames,
                                "framesWritten=%d szFrames=%d szBytes=%u frameSize=%u",
                                framesWritten, szFrames, szBytes, frameSize);
            return framesWritten * frameSize;
        } else {
            --tries;
            switch (-framesWritten) {
            case EIO:
            case EAGAIN:
                if (tries > 0) {
                    break;
                }
                [[fallthrough]];

            default:
                ALOGW("%s:%d pcm_writei failed with '%s' (%d)",
                      __func__, __LINE__, ::pcm_get_error(pcm), framesWritten);
                return FAILURE(-1);
            }
        }
    }
}

Mixer::Mixer(unsigned card, bool capture): mMixer(mixerGetOrOpen(card)) {
    // Applied before the port's pcm_open(), so DAPM sees the codec input
    // muxes and the AFE interconnect already in place.  Only touch the
    // direction that owns this mixer: a call stream can have playback and
    // capture open at the same time.
    if (!mMixer) return;
    mixerApplyNikelCommon(mMixer);
    if (capture) {
        mixerApplyNikelCapture(mMixer);
    } else {
        mixerApplyNikelPlayback(mMixer, false);
    }
}

Mixer::~Mixer() {
    if (mMixer) {
        LOG_ALWAYS_FATAL_IF(!mixerUnref(mMixer));
    }
}

}  // namespace talsa
}  // namespace implementation
}  // namespace CPP_VERSION
}  // namespace audio
}  // namespace hardware
}  // namespace android
