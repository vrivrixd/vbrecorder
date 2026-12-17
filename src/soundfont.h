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
 * The soundfonts of the MIDI files in background audio, opened once and
 * shared by every source that uses them.
 *
 * Without a soundfont of the user's, the MIDI files play with the sounds of
 * Windows itself: its General MIDI set (gm.dls, the sounds of the Microsoft
 * GS Wavetable Synth) is a DLS file, which BASSMIDI does not read, so it is
 * converted here into a soundfont, in memory, from the copy on the computer.
 * Nothing of it comes with the program.
 *
 * A soundfont can be preloaded: all its samples are read into memory on a
 * thread of their own, so no note goes missing while a sample is read for
 * the first time in the middle of the recording.
 */
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "bass_api.h"

namespace soundfonts {

/* The soundfont of that file, or Windows' own for an empty path; 0 if it
   does not open. Each call must be matched by a Release. */
DWORD Acquire(const BassApi& bass, const std::wstring& path);
void Release(const BassApi& bass, DWORD font);

/* Whether Windows has its General MIDI sounds, and they convert. */
bool WindowsAvailable(const BassApi& bass);

/* These soundfonts are kept loaded, each read whole on a thread of its own;
   the ones preloaded before and not in the list are let go. */
void SetPreloaded(const BassApi& bass, const std::vector<std::wstring>& paths);

/* A DLS file (Downloadable Sounds, levels 1 and 2) as an SF2 soundfont, every
   sound extra_attenuation centibels quieter; empty if it cannot be read. */
std::string DlsToSf2(const std::string& dls, const std::string& name, int extra_attenuation = 0);

}  // namespace soundfonts
