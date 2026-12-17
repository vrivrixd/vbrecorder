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

#include "spatial.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>

namespace {

/* Sound is processed in blocks this long; the point is worked out for each. */
const DWORD BLOCK = 64;
const int SOURCE_RATE = 44100;  // of the measurements
/* The longest delay of an ear, in samples at any rate the program uses. */
const size_t MAX_DELAY = 256;

/* hrtf_kemar.bin, from tools/make_hrtf.py. */
struct RawSet {
    struct Point {
        int elevation, azimuth;
        float delay[2];
        const float* filter[2];
    };
    std::vector<Point> points;
    int taps = 0;
};

float ReadFloat(const unsigned char* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

const RawSet* LoadRaw() {
    static RawSet raw;
    static bool done = false;
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    if (done) return raw.points.empty() ? nullptr : &raw;
    done = true;
    HRSRC res = FindResourceW(nullptr, L"HRTF_KEMAR", MAKEINTRESOURCEW(10));  // RT_RCDATA
    if (!res) return nullptr;
    HGLOBAL mem = LoadResource(nullptr, res);
    const unsigned char* data = mem ? (const unsigned char*)LockResource(mem) : nullptr;
    DWORD size = SizeofResource(nullptr, res);
    if (!data || size < 8 || std::memcmp(data, "KMR2", 4) != 0) return nullptr;
    unsigned count = data[4] | (data[5] << 8), taps = data[6] | (data[7] << 8);
    size_t each = 12 + (size_t)taps * 8;
    if (size < 8 + count * each) return nullptr;
    raw.taps = (int)taps;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned char* p = data + 8 + i * each;
        RawSet::Point pt;
        pt.elevation = (short)(p[0] | (p[1] << 8));
        pt.azimuth = (short)(p[2] | (p[3] << 8));
        pt.delay[0] = ReadFloat(p + 4);
        pt.delay[1] = ReadFloat(p + 8);
        // The resource is aligned as the file is: read through memcpy-safe
        // copies when the set is built.
        pt.filter[0] = (const float*)(p + 12);
        pt.filter[1] = (const float*)(p + 12 + taps * 4);
        raw.points.push_back(pt);
    }
    return &raw;
}

}  // namespace

/* The responses at one rate: rings of the same elevation, from below to
   above, each with its points from in front to behind. */
struct HrtfSet {
    struct Point {
        double azimuth;
        float delay[2];  // samples at this rate
        std::vector<float> filter[2];
    };
    struct Ring {
        double elevation;
        std::vector<Point> points;
    };
    std::vector<Ring> rings;
    size_t taps = 0;
};

namespace {

std::shared_ptr<const HrtfSet> SetFor(int rate) {
    static std::map<int, std::weak_ptr<const HrtfSet>> cache;
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    if (auto kept = cache[rate].lock()) return kept;
    const RawSet* raw = LoadRaw();
    if (!raw || rate <= 0) return nullptr;
    auto set = std::make_shared<HrtfSet>();
    // To the rate of the source, by linear interpolation: minimum-phase
    // filters are short and smooth enough for it.
    const double ratio = (double)SOURCE_RATE / rate;
    set->taps = (size_t)std::ceil(raw->taps / ratio);
    auto tap = [](const float* f, int k) {
        float v;
        std::memcpy(&v, f + k, 4);
        return (double)v;
    };
    // The loudness of the sound stays about the same: the filters are scaled
    // so that, on average around the head, each ear gets as much as went in.
    double energy = 0;
    int counted = 0;
    for (auto& p : raw->points) {
        if (p.elevation != 0) continue;
        for (int ear = 0; ear < 2; ++ear)
            for (int k = 0; k < raw->taps; ++k) energy += tap(p.filter[ear], k) * tap(p.filter[ear], k);
        counted += 2;
    }
    const double scale = counted && energy > 0 ? 1.0 / std::sqrt(energy / counted) : 1.0;
    for (auto& p : raw->points) {
        if (set->rings.empty() || set->rings.back().elevation != p.elevation)
            set->rings.push_back(HrtfSet::Ring{(double)p.elevation, {}});
        HrtfSet::Point out;
        out.azimuth = p.azimuth;
        for (int ear = 0; ear < 2; ++ear) {
            out.delay[ear] = (float)(p.delay[ear] / ratio);
            out.filter[ear].resize(set->taps);
            for (size_t t = 0; t < set->taps; ++t) {
                double x = t * ratio;
                int i = (int)x;
                double f = x - i;
                double a = i < raw->taps ? tap(p.filter[ear], i) : 0.0;
                double b = i + 1 < raw->taps ? tap(p.filter[ear], i + 1) : 0.0;
                // The sum of the samples stays the same at any rate.
                out.filter[ear][t] = (float)(((1 - f) * a + f * b) * scale * ratio);
            }
        }
        set->rings.back().points.push_back(std::move(out));
    }
    cache[rate] = set;
    return set;
}

}  // namespace

Spatializer::Spatializer(int rate) : set_(SetFor(rate)), rate_(rate) {
    if (!set_) return;
    taps_ = set_->taps;
    for (int ear = 0; ear < 2; ++ear) {
        old_[ear].assign(taps_, 0);
        new_[ear].assign(taps_, 0);
        history_[ear].assign(taps_ - 1 + BLOCK, 0);
    }
    line_.assign(MAX_DELAY + BLOCK + 4, 0);
}

Spatializer::~Spatializer() = default;

void Spatializer::Set(float azimuth, float elevation, float distance, bool turn, float rpm) {
    if (turn && !turn_) angle_ = azimuth;  // turning starts where it is
    azimuth_ = azimuth;
    elevation_ = std::max(-40.0f, std::min(90.0f, elevation));
    gain_ = 1.0f / std::max(1.0f, distance);
    turn_ = turn;
    rpm_ = rpm;
}

void Spatializer::Response(double azimuth, double elevation, std::vector<float>* filter, float* delay) const {
    for (int ear = 0; ear < 2; ++ear) {
        std::fill(filter[ear].begin(), filter[ear].end(), 0.0f);
        delay[ear] = 0;
    }
    // -180 to 180; the left side is the right one with the ears swapped.
    azimuth = std::fmod(azimuth, 360.0);
    if (azimuth > 180) azimuth -= 360;
    if (azimuth < -180) azimuth += 360;
    const int swap = azimuth < 0 ? 1 : 0;
    const double a = std::fabs(azimuth);
    // The rings above and below, then the points on each side in a ring.
    const auto& rings = set_->rings;
    size_t upper = 0;
    while (upper < rings.size() && rings[upper].elevation < elevation) ++upper;
    size_t lower = upper == 0 ? 0 : upper - 1;
    if (upper >= rings.size()) upper = lower = rings.size() - 1;
    double span = rings[upper].elevation - rings[lower].elevation;
    double up_weight = span > 0 ? (elevation - rings[lower].elevation) / span : 1.0;
    auto add_ring = [&](const HrtfSet::Ring& ring, double weight) {
        if (weight <= 0) return;
        const auto& pts = ring.points;
        size_t hi = 0;
        while (hi < pts.size() && pts[hi].azimuth < a) ++hi;
        size_t lo = hi == 0 ? 0 : hi - 1;
        if (hi >= pts.size()) hi = lo = pts.size() - 1;
        double width = pts[hi].azimuth - pts[lo].azimuth;
        double hi_weight = width > 0 ? (a - pts[lo].azimuth) / width : 1.0;
        for (int side = 0; side < 2; ++side) {
            const HrtfSet::Point& p = side ? pts[hi] : pts[lo];
            float w = (float)(weight * (side ? hi_weight : 1 - hi_weight));
            if (w <= 0) continue;
            for (int ear = 0; ear < 2; ++ear) {
                const int to = ear ^ swap;
                delay[to] += w * p.delay[ear];
                for (size_t t = 0; t < taps_; ++t) filter[to][t] += w * p.filter[ear][t];
            }
        }
    };
    if (upper == lower) {
        add_ring(rings[upper], 1.0);
    } else {
        add_ring(rings[lower], 1 - up_weight);
        add_ring(rings[upper], up_weight);
    }
}

void Spatializer::Process(float* data, DWORD frames) {
    if (!set_) return;
    const size_t keep = taps_ - 1, line_len = line_.size();
    for (DWORD done = 0; done < frames;) {
        const DWORD n = std::min(BLOCK, frames - done);
        float* x = data + (size_t)done * 2;
        // Where the sound is at the end of this block.
        double azimuth = azimuth_;
        if (turn_) {
            angle_ = std::fmod(angle_ + rpm_ * 6.0 * n / rate_, 360.0);  // rpm * 360 / 60
            azimuth = angle_;
        }
        float delay[2];
        Response(azimuth, elevation_, new_, delay);
        if (!primed_) {
            for (int ear = 0; ear < 2; ++ear) {
                old_[ear] = new_[ear];
                old_delay_[ear] = delay[ear];
            }
            primed_ = true;
        }
        for (DWORD f = 0; f < n; ++f) {
            // The sound, both channels in one, into the line both ears read.
            line_[line_pos_] = 0.5f * (x[f * 2] + x[f * 2 + 1]) * gain_;
            // Each ear reads it as late as the sound takes to reach it,
            // moving smoothly from where it was to where it is going.
            const float w = (f + 1.0f) / n;
            for (int ear = 0; ear < 2; ++ear) {
                double d = old_delay_[ear] + w * (delay[ear] - old_delay_[ear]);
                d = std::max(0.0, std::min((double)MAX_DELAY, d));
                size_t whole = (size_t)d;
                float frac = (float)(d - whole);
                // Cubic (Hermite) between the four samples around it.
                auto at = [&](size_t back) { return line_[(line_pos_ + line_len - back) % line_len]; };
                float ym1 = at(whole == 0 ? 0 : whole - 1), y0 = at(whole), y1 = at(whole + 1), y2 = at(whole + 2);
                float c1 = 0.5f * (y1 - ym1), c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2,
                      c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
                history_[ear][keep + f] = ((c3 * frac + c2) * frac + c1) * frac + y0;
            }
            line_pos_ = (line_pos_ + 1) % line_len;
        }
        // Each ear's filter: from the old one to the new one over the block.
        for (int ear = 0; ear < 2; ++ear) {
            const std::vector<float>& h_old = old_[ear];
            const std::vector<float>& h_new = new_[ear];
            for (DWORD f = 0; f < n; ++f) {
                const float* in = &history_[ear][keep + f];
                float a = 0, b = 0;
                for (size_t t = 0; t < taps_; ++t) {
                    float s = in[-(ptrdiff_t)t];
                    a += h_old[t] * s;
                    b += h_new[t] * s;
                }
                float w = (f + 1.0f) / n;
                x[f * 2 + ear] = a + w * (b - a);
            }
            // What the next block needs from this one.
            std::memmove(history_[ear].data(), history_[ear].data() + n, keep * sizeof(float));
            std::swap(old_[ear], new_[ear]);
            old_delay_[ear] = delay[ear];
        }
        done += n;
    }
}
