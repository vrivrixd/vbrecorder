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

#include "soundfont.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "util.h"

namespace soundfonts {

/* ---- DLS to SF2 ---- */

namespace {

DWORD U32(const std::string& d, size_t at) {
    if (at + 4 > d.size()) return 0;
    return (BYTE)d[at] | ((BYTE)d[at + 1] << 8) | ((BYTE)d[at + 2] << 16) | ((DWORD)(BYTE)d[at + 3] << 24);
}
WORD U16(const std::string& d, size_t at) {
    if (at + 2 > d.size()) return 0;
    return (WORD)((BYTE)d[at] | ((BYTE)d[at + 1] << 8));
}

struct Chunk {
    std::string id;  // the id, or for a LIST its type
    bool list;
    size_t data, size;  // where its contents are (after a LIST's type), and their size
};

/* The chunks between begin and end. */
std::vector<Chunk> Chunks(const std::string& d, size_t begin, size_t end) {
    std::vector<Chunk> out;
    end = std::min(end, d.size());
    for (size_t at = begin; at + 8 <= end;) {
        std::string id = d.substr(at, 4);
        size_t size = U32(d, at + 4);
        if (at + 8 + size > end) size = end - at - 8;
        if (id == "LIST" || id == "RIFF") {
            if (size >= 4) out.push_back(Chunk{d.substr(at + 8, 4), true, at + 12, size - 4});
        } else {
            out.push_back(Chunk{id, false, at + 8, size});
        }
        at += 8 + size + (size & 1);
    }
    return out;
}

const Chunk* Find(const std::vector<Chunk>& chunks, const char* id, bool list) {
    for (auto& c : chunks)
        if (c.list == list && c.id == id) return &c;
    return nullptr;
}

/* The sample of a wave or of a region: its pitch, gain and loop. */
struct Wsmp {
    bool present = false;
    int unity = 60;
    int fine = 0;           // cents
    double attenuation = 0;  // cB
    bool loop = false;
    DWORD loop_start = 0, loop_length = 0;
};

Wsmp ReadWsmp(const std::string& d, const Chunk* c) {
    Wsmp w;
    if (!c || c->size < 20) return w;
    DWORD header = U32(d, c->data);
    w.present = true;
    w.unity = U16(d, c->data + 4) & 0x7F;
    w.fine = (short)U16(d, c->data + 6);
    // A relative gain, in 1/655360 dB: below 0, quieter.
    w.attenuation = std::max(0.0, -(double)(LONG)U32(d, c->data + 8) / 65536.0);
    DWORD loops = U32(d, c->data + 16);
    if (loops > 0 && header + 16 <= c->size) {
        size_t at = c->data + header;
        w.loop = true;
        w.loop_start = U32(d, at + 8);
        w.loop_length = U32(d, at + 12);
    }
    return w;
}

struct Wave {
    std::vector<short> pcm;
    DWORD rate = 22050;
    Wsmp wsmp;
    DWORD start = 0;  // in the soundfont's sample data
};

/* The values of an articulation, in SF2 units, by SF2 generator. */
typedef std::map<int, int> Gens;

enum {
    GEN_START_LOOP = 2, GEN_END_LOOP = 3, GEN_PAN = 17, GEN_DELAY_VIB = 23, GEN_FREQ_VIB = 24,
    GEN_DELAY_VOL = 33, GEN_ATTACK_VOL = 34, GEN_HOLD_VOL = 35, GEN_DECAY_VOL = 36, GEN_SUSTAIN_VOL = 37,
    GEN_RELEASE_VOL = 38, GEN_KEY_TO_DECAY = 40, GEN_INSTRUMENT = 41, GEN_KEY_RANGE = 43, GEN_VEL_RANGE = 44,
    GEN_START_LOOP_COARSE = 45, GEN_ATTENUATION = 48, GEN_END_LOOP_COARSE = 50, GEN_FINE_TUNE = 52,
    GEN_SAMPLE = 53, GEN_SAMPLE_MODES = 54, GEN_EXCLUSIVE = 57, GEN_ROOT_KEY = 58,
};

int TimeCents(LONG scale) {
    if (scale == (LONG)0x80000000) return -12000;  // no time at all
    return std::max(-12000, std::min(8000, (int)std::lround(scale / 65536.0)));
}

/* The connection blocks of an articulation that are plain values (no
   source), in SF2 terms; added to gens, the later ones winning. Pitch and
   gain go into fine and attenuation. */
void ReadArticulation(const std::string& d, const Chunk* lart, Gens& gens, double& fine, double& attenuation) {
    if (!lart) return;
    for (auto& art : Chunks(d, lart->data, lart->data + lart->size)) {
        if (art.list || (art.id != "art1" && art.id != "art2") || art.size < 8) continue;
        DWORD header = U32(d, art.data), count = U32(d, art.data + 4);
        for (DWORD i = 0; i < count; ++i) {
            size_t at = art.data + header + i * 12;
            if (at + 12 > art.data + art.size) break;
            WORD source = U16(d, at), control = U16(d, at + 2), dest = U16(d, at + 4);
            LONG scale = (LONG)U32(d, at + 8);
            if (control != 0) continue;
            if (source == 3 && dest == 0x207) {  // key number to EG1 decay: per key in SF2
                gens[GEN_KEY_TO_DECAY] = (int)std::lround(scale / 65536.0 / 128.0);
                continue;
            }
            if (source != 0) continue;
            switch (dest) {
                case 0x001: attenuation += -scale / 65536.0; break;  // gain, in 0.1 dB
                case 0x003: fine += scale / 65536.0; break;          // pitch, in cents
                case 0x004: gens[GEN_PAN] = std::max(-500, std::min(500, (int)std::lround(scale / 65536.0))); break;
                case 0x104: gens[GEN_FREQ_VIB] = std::max(-16000, std::min(4500, (int)std::lround(scale / 65536.0))); break;
                case 0x105: gens[GEN_DELAY_VIB] = TimeCents(scale); break;
                case 0x206: gens[GEN_ATTACK_VOL] = TimeCents(scale); break;
                case 0x207: gens[GEN_DECAY_VOL] = TimeCents(scale); break;
                case 0x209: gens[GEN_RELEASE_VOL] = TimeCents(scale); break;
                case 0x20B: gens[GEN_DELAY_VOL] = TimeCents(scale); break;
                case 0x20C: gens[GEN_HOLD_VOL] = TimeCents(scale); break;
                case 0x20A: {
                    // In tenths of a percent of the level; SF2 wants how far below.
                    double level = std::max(0.0, std::min(1000.0, scale / 65536.0)) / 1000.0;
                    gens[GEN_SUSTAIN_VOL] = level <= 0.0001 ? 1440 : std::min(1440, (int)std::lround(-200.0 * std::log10(level)));
                    break;
                }
            }
        }
    }
}

void Put16(std::string& o, int v) {
    o += (char)(v & 0xFF);
    o += (char)((v >> 8) & 0xFF);
}
void Put32(std::string& o, DWORD v) {
    for (int i = 0; i < 4; ++i) o += (char)((v >> (8 * i)) & 0xFF);
}
void PutName(std::string& o, const std::string& name) {
    std::string n = name.substr(0, 19);
    o += n;
    o.append(20 - n.size(), '\0');
}
std::string Riff(const char* id, const std::string& body) {
    std::string o(id, 4);
    Put32(o, (DWORD)body.size());
    o += body;
    if (body.size() & 1) o += '\0';
    return o;
}
std::string List(const char* type, const std::string& body) { return Riff("LIST", std::string(type, 4) + body); }

}  // namespace

std::string DlsToSf2(const std::string& d, const std::string& name, int extra_attenuation) {
    if (d.size() < 12 || d.compare(0, 4, "RIFF") != 0 || d.compare(8, 4, "DLS ") != 0) return std::string();
    auto top = Chunks(d, 12, d.size());
    const Chunk* lins = Find(top, "lins", true);
    const Chunk* wvpl = Find(top, "wvpl", true);
    const Chunk* ptbl = Find(top, "ptbl", false);
    if (!lins || !wvpl) return std::string();

    // The waves, by where they are in the pool.
    std::vector<Wave> waves;
    std::map<size_t, size_t> wave_at;  // offset in the pool -> index
    for (auto& c : Chunks(d, wvpl->data, wvpl->data + wvpl->size)) {
        if (!c.list || c.id != "wave") continue;
        auto parts = Chunks(d, c.data, c.data + c.size);
        const Chunk* fmt = Find(parts, "fmt ", false);
        const Chunk* data = Find(parts, "data", false);
        Wave w;
        if (fmt && data && fmt->size >= 16 && U16(d, fmt->data) == 1) {
            int chans = std::max<int>(1, U16(d, fmt->data + 2));
            int bits = U16(d, fmt->data + 14);
            w.rate = U32(d, fmt->data + 4);
            size_t frame = (size_t)chans * (bits / 8);
            size_t frames = frame ? data->size / frame : 0;
            w.pcm.resize(frames);
            for (size_t i = 0; i < frames; ++i) {
                size_t at = data->data + i * frame;  // the first channel only
                w.pcm[i] = bits == 8 ? (short)(((BYTE)d[at] - 128) << 8) : (short)U16(d, at);
            }
        }
        w.wsmp = ReadWsmp(d, Find(parts, "wsmp", false));
        // The pool table counts from the "LIST" of each wave.
        wave_at[c.data - 12 - wvpl->data] = waves.size();
        waves.push_back(std::move(w));
    }
    std::vector<int> cue;  // pool table: index -> wave
    if (ptbl && ptbl->size >= 8) {
        DWORD header = U32(d, ptbl->data), count = U32(d, ptbl->data + 4);
        for (DWORD i = 0; i < count && header + i * 4 + 4 <= ptbl->size; ++i) {
            auto found = wave_at.find(U32(d, ptbl->data + header + i * 4));
            cue.push_back(found == wave_at.end() ? -1 : (int)found->second);
        }
    }
    auto wave_of = [&](DWORD index) -> int {
        if (!cue.empty()) return index < cue.size() ? cue[index] : -1;
        return index < waves.size() ? (int)index : -1;
    };

    // Sample data: each wave, then 46 samples of silence, as SF2 wants.
    std::string smpl, shdr;
    for (size_t i = 0; i < waves.size(); ++i) {
        Wave& w = waves[i];
        w.start = (DWORD)(smpl.size() / 2);
        for (short s : w.pcm) Put16(smpl, s);
        smpl.append(46 * 2, '\0');
        DWORD end = w.start + (DWORD)w.pcm.size();
        DWORD ls = w.start, le = w.start;
        if (w.wsmp.loop) {
            ls = std::min(end, w.start + w.wsmp.loop_start);
            le = std::min(end, ls + w.wsmp.loop_length);
        }
        PutName(shdr, "wave" + std::to_string(i));
        Put32(shdr, w.start);
        Put32(shdr, end);
        Put32(shdr, ls);
        Put32(shdr, le);
        Put32(shdr, w.rate);
        shdr += (char)(w.wsmp.present ? w.wsmp.unity : 60);
        shdr += (char)0;  // the tuning goes in each zone
        Put16(shdr, 0);
        Put16(shdr, 1);  // mono
    }
    PutName(shdr, "EOS");
    shdr.append(26, '\0');

    // Instruments: one zone per region; presets: one per instrument.
    std::string phdr, pbag, pgen, inst, ibag, igen;
    int instruments = 0, izones = 0, igens = 0;
    std::vector<std::pair<std::pair<int, int>, int>> presets;  // (bank, program) -> instrument
    for (auto& ins : Chunks(d, lins->data, lins->data + lins->size)) {
        if (!ins.list || ins.id != "ins ") continue;
        auto parts = Chunks(d, ins.data, ins.data + ins.size);
        const Chunk* insh = Find(parts, "insh", false);
        const Chunk* lrgn = Find(parts, "lrgn", true);
        if (!insh || !lrgn || insh->size < 12) continue;
        DWORD bank = U32(d, insh->data + 4), program = U32(d, insh->data + 8) & 0x7F;
        const bool drums = (bank & 0x80000000) != 0;
        const int sf_bank = drums ? 128 : (int)((bank >> 8) & 0x7F);
        Gens global;
        double global_fine = 0, global_att = 0;
        const Chunk* lart = Find(parts, "lart", true);
        if (!lart) lart = Find(parts, "lar2", true);
        ReadArticulation(d, lart, global, global_fine, global_att);

        std::string ins_name = "ins" + std::to_string(instruments);
        if (const Chunk* info = Find(parts, "INFO", true)) {
            auto items = Chunks(d, info->data, info->data + info->size);
            if (const Chunk* nm = Find(items, "INAM", false)) {
                ins_name = d.substr(nm->data, nm->size);
                ins_name = ins_name.substr(0, ins_name.find('\0'));
                while (!ins_name.empty() && ins_name.back() == ' ') ins_name.pop_back();
            }
        }
        const int first_zone = izones;
        for (auto& rgn : Chunks(d, lrgn->data, lrgn->data + lrgn->size)) {
            if (!rgn.list || (rgn.id != "rgn " && rgn.id != "rgn2")) continue;
            auto rp = Chunks(d, rgn.data, rgn.data + rgn.size);
            const Chunk* rgnh = Find(rp, "rgnh", false);
            const Chunk* wlnk = Find(rp, "wlnk", false);
            if (!rgnh || !wlnk || rgnh->size < 12 || wlnk->size < 12) continue;
            int wi = wave_of(U32(d, wlnk->data + 8));
            if (wi < 0 || waves[wi].pcm.empty()) continue;
            const Wave& w = waves[wi];
            Wsmp ws = ReadWsmp(d, Find(rp, "wsmp", false));
            if (!ws.present) ws = w.wsmp;
            Gens gens = global;
            double fine = global_fine + ws.fine, att = global_att + ws.attenuation;
            const Chunk* rart = Find(rp, "lart", true);
            if (!rart) rart = Find(rp, "lar2", true);
            if (rart) {
                // A region's own articulation takes the place of the instrument's.
                gens.clear();
                fine = ws.fine;
                att = ws.attenuation;
                ReadArticulation(d, rart, gens, fine, att);
            }
            // keyRange and velRange come first, sampleID last.
            Put16(ibag, igens);
            Put16(ibag, 0);
            ++izones;
            auto gen = [&](int op, int amount) {
                Put16(igen, op);
                Put16(igen, amount);
                ++igens;
            };
            gen(GEN_KEY_RANGE, (U16(d, rgnh->data) & 0x7F) | ((U16(d, rgnh->data + 2) & 0x7F) << 8));
            gen(GEN_VEL_RANGE, (U16(d, rgnh->data + 4) & 0x7F) | ((U16(d, rgnh->data + 6) & 0x7F) << 8));
            // Defaults of DLS that SF2 does not share: no time is no time.
            for (int op : {GEN_DELAY_VOL, GEN_ATTACK_VOL, GEN_HOLD_VOL, GEN_DECAY_VOL, GEN_RELEASE_VOL})
                if (!gens.count(op)) gens[op] = -12000;
            for (auto& g : gens) gen(g.first, g.second);
            int cb = std::max(0, std::min(1440, (int)std::lround(att) + extra_attenuation));
            if (cb) gen(GEN_ATTENUATION, cb);
            gen(GEN_ROOT_KEY, ws.unity);
            int cents = (int)std::lround(fine);
            if (cents) gen(GEN_FINE_TUNE, std::max(-99, std::min(99, cents)));
            if (int group = U16(d, rgnh->data + 10)) gen(GEN_EXCLUSIVE, group);
            if (ws.loop && ws.loop_length > 0) {
                // The loop of the region, as offsets from the wave's own.
                DWORD end = w.start + (DWORD)w.pcm.size();
                long long ls = std::min<long long>(end, (long long)w.start + ws.loop_start);
                long long le = std::min<long long>(end, ls + ws.loop_length);
                long long base_s = w.start, base_e = w.start;
                if (w.wsmp.loop) {
                    base_s = std::min<long long>(end, (long long)w.start + w.wsmp.loop_start);
                    base_e = std::min<long long>(end, base_s + w.wsmp.loop_length);
                }
                long long ds = ls - base_s, de = le - base_e;
                if (ds) {
                    if (ds / 32768) gen(GEN_START_LOOP_COARSE, (int)(ds / 32768));
                    if (ds % 32768) gen(GEN_START_LOOP, (int)(ds % 32768));
                }
                if (de) {
                    if (de / 32768) gen(GEN_END_LOOP_COARSE, (int)(de / 32768));
                    if (de % 32768) gen(GEN_END_LOOP, (int)(de % 32768));
                }
                gen(GEN_SAMPLE_MODES, 1);
            }
            gen(GEN_SAMPLE, wi);
        }
        if (izones == first_zone) continue;
        PutName(inst, ins_name);
        Put16(inst, first_zone);
        presets.push_back({{sf_bank, (int)program}, instruments});
        ++instruments;
        // The preset takes the name of its instrument.
        PutName(phdr, ins_name);
        Put16(phdr, (int)program);
        Put16(phdr, sf_bank);
        Put16(phdr, (int)presets.size() - 1);
        Put32(phdr, 0);
        Put32(phdr, 0);
        Put32(phdr, 0);
        Put16(pbag, (int)presets.size() - 1);
        Put16(pbag, 0);
        Put16(pgen, GEN_INSTRUMENT);
        Put16(pgen, instruments - 1);
    }
    if (presets.empty()) return std::string();
    // The terminal records.
    PutName(phdr, "EOP");
    Put16(phdr, 0);
    Put16(phdr, 0);
    Put16(phdr, (int)presets.size());
    phdr.append(12, '\0');
    Put16(pbag, (int)presets.size());
    Put16(pbag, 0);
    std::string pmod(10, '\0'), imod(10, '\0');
    pgen.append(4, '\0');
    PutName(inst, "EOI");
    Put16(inst, izones);
    Put16(ibag, igens);
    Put16(ibag, 0);
    igen.append(4, '\0');

    std::string info;
    {
        std::string ifil;
        Put16(ifil, 2);
        Put16(ifil, 1);
        info += Riff("ifil", ifil);
        info += Riff("isng", std::string("EMU8000", 8));
        std::string nm = name + '\0';
        if (nm.size() & 1) nm += '\0';
        info += Riff("INAM", nm);
    }
    std::string body = std::string("sfbk") + List("INFO", info) + List("sdta", Riff("smpl", smpl)) +
                       List("pdta", Riff("phdr", phdr) + Riff("pbag", pbag) + Riff("pmod", pmod) +
                                        Riff("pgen", pgen) + Riff("inst", inst) + Riff("ibag", ibag) +
                                        Riff("imod", imod) + Riff("igen", igen) + Riff("shdr", shdr));
    return Riff("RIFF", body);
}

/* ---- The shared soundfonts ---- */

namespace {

struct Entry {
    DWORD font = 0;
    int refs = 0;
};

std::mutex mutex_;
std::map<std::wstring, Entry> fonts_;     // by path in lower case; "" is Windows'
std::set<std::wstring> preloaded_;        // paths, in lower case
std::string windows_sf2_;                 // Windows' sounds, converted; kept while it is open
int windows_state_ = 0;                   // 0 not tried, 1 converted, -1 not there

const wchar_t* const WINDOWS_KEY = L"";

bool ReadWholeFile(const std::wstring& path, std::string* out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (1LL << 30);
    if (ok) {
        out->resize((size_t)size.QuadPart);
        DWORD got = 0;
        ok = ReadFile(f, &(*out)[0], (DWORD)size.QuadPart, &got, nullptr) && got == (DWORD)size.QuadPart;
    }
    CloseHandle(f);
    return ok;
}

/* With the lock held. */
DWORD OpenLocked(const BassApi& b, const std::wstring& path) {
    if (!b.MidiFontInit) return 0;
    if (path.empty()) {
        if (windows_state_ == 0) {
            windows_state_ = -1;
            wchar_t dir[MAX_PATH];
            UINT n = GetSystemDirectoryW(dir, MAX_PATH);
            std::string dls;
            if (n > 0 && n < MAX_PATH && ReadWholeFile(JoinPath(dir, L"drivers\\gm.dls"), &dls)) {
                // 6 dB down: BASSMIDI plays them louder than Windows does,
                // and a song at full strength went past the top.
                windows_sf2_ = DlsToSf2(dls, "Windows General MIDI", 60);
                if (!windows_sf2_.empty()) windows_state_ = 1;
            }
        }
        if (windows_state_ != 1) return 0;
        return b.MidiFontInit(windows_sf2_.data(), BASS_MIDI_FONT_MEM);
    }
    return b.MidiFontInit(path.c_str(), BASS_UNICODE);
}

}  // namespace

DWORD Acquire(const BassApi& b, const std::wstring& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::wstring key = ToLower(path);
    Entry& e = fonts_[key];
    if (!e.font) e.font = OpenLocked(b, path);
    if (!e.font) {
        fonts_.erase(key);
        return 0;
    }
    ++e.refs;
    return e.font;
}

void Release(const BassApi& b, DWORD font) {
    if (!font) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = fonts_.begin(); it != fonts_.end(); ++it) {
        if (it->second.font != font) continue;
        if (--it->second.refs <= 0) {
            if (b.MidiFontFree) b.MidiFontFree(font);
            fonts_.erase(it);
        }
        return;
    }
}

bool WindowsAvailable(const BassApi& b) {
    DWORD font = Acquire(b, WINDOWS_KEY);
    Release(b, font);
    return font != 0;
}

void SetPreloaded(const BassApi& b, const std::vector<std::wstring>& paths) {
    std::set<std::wstring> wanted;
    for (auto& p : paths)
        if (!p.empty()) wanted.insert(p);
    std::vector<std::wstring> start, stop;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& p : wanted)
            if (!preloaded_.count(ToLower(p))) start.push_back(p);
        for (auto& p : preloaded_) {
            bool keep = false;
            for (auto& w : wanted) keep = keep || ToLower(w) == p;
            if (!keep) stop.push_back(p);
        }
        for (auto& p : start) preloaded_.insert(ToLower(p));
        for (auto& p : stop) preloaded_.erase(p);
    }
    // The ones let go: the reference the preloading held.
    for (auto& p : stop) {
        DWORD font = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = fonts_.find(p);
            if (it != fonts_.end()) font = it->second.font;
        }
        Release(b, font);
    }
    // The new ones: opened now, read whole on a thread of their own, kept
    // open until let go.
    for (auto& p : start) {
        DWORD font = Acquire(b, p);
        if (!font) {
            std::lock_guard<std::mutex> lock(mutex_);
            preloaded_.erase(ToLower(p));
            continue;
        }
        if (!b.MidiFontLoad) continue;
        DWORD extra = Acquire(b, p);  // held by the thread while it reads
        const BassApi* api = &b;
        std::thread([api, extra] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            api->MidiFontLoad(extra, -1, -1);
            Release(*api, extra);
        }).detach();
    }
}

}  // namespace soundfonts
