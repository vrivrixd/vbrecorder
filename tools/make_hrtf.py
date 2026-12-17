"""Builds res/hrtf_kemar.bin, the head-related impulse responses of the 3D
sound effect, from the diffuse-field equalized set of the MIT KEMAR
measurements (https://sound.media.mit.edu/resources/KEMAR.html, diffuse.zip):

    python tools/make_hrtf.py path/to/diffuse

As OpenAL Soft does with the same measurements, each response is split in
two: the time the sound takes to reach each ear, and a minimum-phase filter
for the color the ear gives it. Between two points, the filters blend
smoothly and the delays move gradually, so a sound that moves around the
head does not get the hollow, phasey sound that blending the raw responses
gives at the sides.

The set has 368 positions, at elevations from -40 to 90 degrees and azimuths
from 0 (in front) to 180 (behind), on the right side; the left side is the
same with the ears swapped. Measured at 44100 Hz.

The file: "KMR2", then the number of positions and of filter samples (uint16
each), then per position its elevation and azimuth (int16 each), the delays
of the left and right ears in samples at 44100 Hz (float32 each), and the
left and right filters (float32 each, one after the other), little-endian.

The data is Copyright 1994 by the MIT Media Laboratory, "provided free with no
restrictions on use, provided the authors are cited when the data is used in
any research or commercial application": Bill Gardner and Keith Martin, MIT
Media Lab Machine Listening Group.

Needs numpy.
"""
import os
import re
import struct
import sys

import numpy as np

TAPS = 64          # of the minimum-phase filters
UPSAMPLE = 8       # for finding the onsets between samples
ONSET = 0.15       # of the peak: where the sound reaches the ear


def read_pair(path):
    data = open(path, 'rb').read()
    assert data[:4] == b'RIFF' and data[8:12] == b'WAVE'
    assert struct.unpack('<HIIHH', data[22:36])[0] == 2
    pos = data.index(b'data') + 8
    size = struct.unpack('<I', data[pos - 4:pos])[0]
    v = np.frombuffer(data[pos:pos + size], dtype='<i2').astype(np.float64) / 32768.0
    return v[0::2].copy(), v[1::2].copy()


def onset(h):
    """Where the response first reaches ONSET of its peak, in samples."""
    n = len(h) * UPSAMPLE
    spectrum = np.fft.rfft(h)
    up = np.fft.irfft(spectrum, n) * UPSAMPLE
    env = np.abs(up)
    first = int(np.argmax(env >= ONSET * env.max()))
    return first / UPSAMPLE


def minimum_phase(h):
    n = 2048
    mag = np.abs(np.fft.fft(h, n))
    mag = np.maximum(mag, 1e-6 * mag.max())
    cep = np.fft.ifft(np.log(mag)).real
    fold = np.zeros(n)
    fold[0] = 1
    fold[1:n // 2] = 2
    fold[n // 2] = 1
    out = np.fft.ifft(np.exp(np.fft.fft(cep * fold))).real[:TAPS]
    # A short fade at the end, so the cut makes no ripple.
    fade = 8
    out[-fade:] *= 0.5 * (1 + np.cos(np.linspace(0, np.pi, fade)))
    return out


def main():
    root = sys.argv[1]
    entries = []
    for folder in os.listdir(root):
        for name in os.listdir(os.path.join(root, folder)):
            m = re.match(r'H(-?\d+)e(\d+)a\.wav$', name)
            if not m:
                continue
            left, right = read_pair(os.path.join(root, folder, name))
            entries.append([int(m.group(1)), int(m.group(2)), onset(left), onset(right),
                            minimum_phase(left), minimum_phase(right)])
    entries.sort(key=lambda e: (e[0], e[1]))
    # Only the difference matters: the earliest ear of all is at 0.
    first = min(min(e[2], e[3]) for e in entries)
    out = b'KMR2' + struct.pack('<HH', len(entries), TAPS)
    for elev, azim, dl, dr, fl, fr in entries:
        out += struct.pack('<hhff', elev, azim, dl - first, dr - first)
        out += fl.astype('<f4').tobytes() + fr.astype('<f4').tobytes()
    target = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'res', 'hrtf_kemar.bin')
    open(target, 'wb').write(out)
    front = next(e for e in entries if e[0] == 0 and e[1] == 0)
    side = next(e for e in entries if e[0] == 0 and e[1] == 90)
    print(len(entries), 'positions,', len(out), 'bytes; delays in front %.2f/%.2f, at 90 %.2f/%.2f' %
          (front[2] - first, front[3] - first, side[2] - first, side[3] - first))


if __name__ == '__main__':
    main()
