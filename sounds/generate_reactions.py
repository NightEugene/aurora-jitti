"""Render expressive reaction cues; CC0 voice/clap sources plus original synthesis.

All outputs are mono 44.1 kHz PCM16 for QSoundEffect on Aurora Qt 5.6.
Run after generate.py. Attribution and reproducible source trims: ATTRIBUTION.txt.
"""
import math
import random
import struct
import wave
from pathlib import Path

RATE = 44100
HERE = Path(__file__).parent


def read_source(name):
    with wave.open(str(HERE / 'sources' / (name + '.wav')), 'rb') as source:
        assert source.getparams()[:3] == (1, 2, RATE)
        raw = source.readframes(source.getnframes())
    values = [n[0] / 32768 for n in struct.iter_unpack('<h', raw)]
    peak = max(abs(n) for n in values) or 1
    return [n / peak for n in values]


def write(name, values, peak=.60):
    maximum = max(abs(n) for n in values) or 1
    frames = b''.join(struct.pack('<h', round(n / maximum * peak * 32767)) for n in values)
    with wave.open(str(HERE / ('reaction-' + name + '.wav')), 'wb') as output:
        output.setparams((1, 2, RATE, 0, 'NONE', 'not compressed'))
        output.writeframes(frames)


def tone(t, start, duration, freq, end=None, level=1):
    local = t - start
    if not 0 <= local < duration:
        return 0
    envelope = min(1, local / .006) * (1 - local / duration)**2
    slope = 0 if end is None else (end - freq) / duration
    phase = 2 * math.pi * (freq * local + slope * local * local / 2)
    return level * envelope * (math.sin(phase) + .12 * math.sin(phase * 2))


def generate():
    # Warm two-part approval pop, instead of a notification beep.
    write('like', [tone(i/RATE, 0, .18, 700, 420)
                   + tone(i/RATE, .13, .25, 980, 650, .65)
                   for i in range(int(.43*RATE))])

    clap = read_source('clap')
    output = [0.0] * int(.95*RATE)
    for start, level in [(0, .8), (.20, 1), (.41, .85), (.64, .7)]:
        offset = int(start*RATE)
        for index, sample in enumerate(clap):
            if offset + index < len(output):
                output[offset + index] += sample * level
    write('clap', output)
    write('laugh', [math.tanh(sample*3) for sample in read_source('laugh')], .52)

    # Light upward swoop ending with a rounded pop.
    write('surprised', [tone(i/RATE, 0, .38, 340, 1400, .5)
                        + tone(i/RATE, .24, .22, 1000, 540)
                        for i in range(int(.52*RATE))])

    rng = random.Random(13)
    breath = 0
    sad, hush = [], []
    for i in range(int(.65*RATE)):
        t = i/RATE
        breath = .86*breath + .14*rng.uniform(-1, 1)
        envelope = math.sin(math.pi*t/.65)**2
        sad.append(.18*breath*envelope + tone(t, .03, .57, 360, 170, .22))
        hush.append(breath*envelope)
    write('boo', sad, .40)
    # Deliberately quieter, soft air cue for "without words".
    write('silence', hush[:int(.48*RATE)] + [hush[int(.48*RATE)+j]*(1-j/(.17*RATE))
                                          for j in range(int(.17*RATE))], .16)

    # Two gentle heartbeats and a short high shimmer.
    write('love', [tone(i/RATE, 0, .18, 170, 110)
                   + tone(i/RATE, .16, .16, 145, 95, .65)
                   + tone(i/RATE, .48, .18, 170, 110, .85)
                   + tone(i/RATE, .64, .16, 145, 95, .55)
                   + tone(i/RATE, .08, .7, 1568, level=.08)
                   + tone(i/RATE, .21, .6, 1976, level=.06)
                   for i in range(int(.9*RATE))], .52)


if __name__ == '__main__':
    generate()
