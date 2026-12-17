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
 * 3D sound: the source, mixed to one channel, is heard from a point around
 * the head, through the responses of the ears of a dummy head measured at
 * that point (the MIT KEMAR measurements, by Bill Gardner and Keith Martin,
 * MIT Media Lab, diffuse-field equalized, inside the executable). As in
 * OpenAL Soft, each response is a delay (the time the sound takes to reach
 * that ear) and a minimum-phase filter (the color the ear gives it). Between
 * the measured points both are interpolated; when the point moves, or turns
 * around the head, the delays glide sample by sample and each block fades
 * from the old filters to the new ones, so it moves without clicks and
 * without the hollow sound of blending raw responses. For headphones.
 */
#pragma once

#include <windows.h>

#include <memory>
#include <vector>

struct HrtfSet;

class Spatializer {
public:
    explicit Spatializer(int rate);
    ~Spatializer();
    Spatializer(const Spatializer&) = delete;
    Spatializer& operator=(const Spatializer&) = delete;

    /* False if the responses could not be read: it then leaves the sound
       as it is. */
    bool Ready() const { return set_ != nullptr; }
    /* azimuth: degrees, 0 in front, 90 to the right, -90 to the left, 180
       behind. elevation: -40 (below) to 90 (above). distance: meters, from
       1, which leaves the loudness as it is. rpm: turns per minute around
       the head when turning, clockwise seen from above; negative, the other
       way. Turning starts from the azimuth. */
    void Set(float azimuth, float elevation, float distance, bool turn, float rpm);
    /* Stereo interleaved, in place: both channels go into one, which comes
       out from the point. */
    void Process(float* data, DWORD frames);

private:
    /* The filters and delays of both ears (left, right) for a point. */
    void Response(double azimuth, double elevation, std::vector<float>* filter, float* delay) const;

    std::shared_ptr<const HrtfSet> set_;
    int rate_;
    size_t taps_ = 0;
    float azimuth_ = 0, elevation_ = 0, gain_ = 1, rpm_ = 0;
    bool turn_ = false;
    double angle_ = 0;  // where the turning is, in degrees
    bool primed_ = false;
    std::vector<float> old_[2], new_[2];  // filters, per ear
    float old_delay_[2] = {0, 0};         // samples, per ear
    std::vector<float> line_;             // the sound in one channel, to be read late
    size_t line_pos_ = 0;
    std::vector<float> history_[2];  // per ear: the last taps_ - 1 samples, then the block
};
