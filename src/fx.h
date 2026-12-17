/*
 * VB Recorder - Windows audio recorder
 * Copyright (C) 2026 Vitor Bruski
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY. See the GNU General Public License for more details.
 *
 * A copy of the license comes with this program, in the LICENSE file. If not,
 * see <https://www.gnu.org/licenses/>.
 */

/*
 * What can be done to the sound of each source: the equalizer, the effects,
 * with their presets, the noise remover, mono, and the side chain. Only the
 * settings live here; the processing is in fx_chain.cpp, and the side
 * chain's in audio_engine.cpp.
 */
#pragma once

#include <string>
#include <vector>

/* Key of the preset that is not one: the values were changed by hand. */
#define FX_CUSTOM L"custom"

const int EQ_BANDS = 10;
const float EQ_MIN_GAIN = -15.0f;
const float EQ_MAX_GAIN = 15.0f;
/* The usual octave bands of 10-band equalizers, from 31 Hz to 16 kHz. */
extern const float EQ_FREQS[EQ_BANDS];

struct EqSettings {
    std::wstring preset = L"flat";
    float preamp = 0.0f;  // dB, applied before the bands so boosts do not clip
    float gain[EQ_BANDS];  // dB, one per band of EQ_FREQS

    EqSettings();
    bool IsFlat() const;
};

/* In the order they are applied, and listed in the Effects dialog. */
enum EffectKind {
    FX_COMPRESSOR,
    FX_PITCH,
    FX_CHORUS,
    FX_FLANGER,
    FX_3D,
    FX_DELAY,
    FX_REVERB,
    FX_CONVOLUTION,
    FX_COUNT
};

struct EffectSettings {
    bool on = false;
    std::wstring preset;        // preset key, or FX_CUSTOM
    std::vector<float> values;  // one per parameter, in the units shown
    std::wstring file;          // for the effects that take one: the impulse response
};

struct NoiseSettings {
    bool on = false;
    float amount = 100.0f;  // percent of the cleaned sound in the result
};

/* The side chain, in the recording only: while a source that reduces the
   others has sound above its threshold, the sources that are reduced go
   down, and come back once it has been quiet for the hold time. A source
   takes no part until it is set to, and is then never reduced. The numbers
   are kept in the .ini. */
enum SidechainRole { SC_REDUCED = 0, SC_REDUCES = 1, SC_NONE = 2 };
enum SidechainParam { SC_THRESHOLD, SC_HOLD, SC_REDUCTION, SC_ATTACK, SC_RELEASE, SC_PARAMS };

struct SidechainSettings {
    int role = SC_NONE;
    float values[SC_PARAMS];  // in the units of SidechainParams()

    SidechainSettings();  // the starting value of each parameter
    bool IsDefault() const;
};

/* The channels of a source that are recorded: a microphone on the left
   channel of an interface, for example, is taken from there alone. */
enum ChannelPick { CHANNEL_BOTH, CHANNEL_LEFT, CHANNEL_RIGHT };

/* How late a source goes into the recording, to line it up with the others
   (a device that delivers its sound late, for example). */
const int SOURCE_DELAY_MAX_MS = 5000;
/* The crossfade of a background audio, in seconds, in steps of half a second. */
const float XFADE_MAX = 20.0f;
const float XFADE_STEP = 0.5f;

struct FxSettings {
    EqSettings eq;
    EffectSettings effects[FX_COUNT];
    NoiseSettings noise;
    SidechainSettings sidechain;
    bool stereo = true;  // false: the source's channels are mixed into one
    int channel = CHANNEL_BOTH;  // a ChannelPick
    int delay_ms = 0;            // 0 to SOURCE_DELAY_MAX_MS
    bool enabled = true;         // unchecked in the list: silent in the recording
    // Background audio: the next file starts this long before the end of the
    // one playing, which goes down over its last fade_out seconds, while the
    // next comes up over its first fade_in seconds; 0 leaves each out.
    float xfade_ahead = 0, xfade_out = 0, xfade_in = 0;
    // Background audio: the soundfont of its MIDI files; empty for Windows'
    // own sounds. Preloaded: read whole into memory beforehand.
    std::wstring soundfont;
    bool soundfont_preload = false;

    FxSettings();  // every effect off, with the values of its first preset

    /* One line for the .ini; empty when everything is at its default. */
    std::wstring Serialize() const;
    static FxSettings Parse(const std::wstring& text);
};

struct EqPreset {
    const wchar_t* key;
    const char* name;  // translatable text
    float preamp;
    float gain[EQ_BANDS];
};

const std::vector<EqPreset>& EqPresets();

/* A control in an effect's dialog. The arrows move it by `step` (1 ms, 1%,
   1 dB...), Page Up and Page Down by `page`. Unlike the other sliders of the
   program, these say the value itself (semitones, milliseconds...), since
   that is what the effect is set in. */
struct FxParam {
    const char* label;  // translatable text
    float min, max;
    int decimals;
    const wchar_t* unit;  // shown after the value, never translated
    bool toggle;          // a check box (0 or 1) instead of a slider
    float step, page;
};

struct FxPreset {
    const wchar_t* key;  // in the .ini
    const char* name;    // translatable text
    std::vector<float> values;
};

struct EffectDef {
    const wchar_t* key;  // in the .ini
    const char* name;    // translatable text
    std::vector<FxParam> params;
    std::vector<FxPreset> presets;  // the first one is the starting point
    bool takes_file = false;        // its dialog asks for a file (the impulse response)
};

const EffectDef& GetEffectDef(int kind);

/* Slider positions: 0 to ParamSteps, one step apart; to value and back. */
int ParamSteps(const FxParam& p);
int ParamPage(const FxParam& p);
float ParamValue(const FxParam& p, int pos);
int ParamPos(const FxParam& p, float value);
/* The value with its unit, as the dialog shows it. */
std::wstring FormatParam(const FxParam& p, float value);

/* The side chain's controls, in the order of SidechainParam: the threshold
   and hold time of a source that reduces the others, then how much and how
   fast a reduced source goes down and comes back. The highest reduction is
   silence. */
const std::vector<FxParam>& SidechainParams();
