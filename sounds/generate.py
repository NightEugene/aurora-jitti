"""Generate the project's original short notification chimes (PCM WAV, no samples)."""
import math, struct, wave
from pathlib import Path
RATE = 44100
CHIMES = {
    'join': [(0, 660, .15), (.11, 880, .23)],
    'leave': [(0, 660, .15), (.11, 440, .23)],
    'hand': [(0, 784, .16), (.14, 988, .16), (.28, 1175, .22)],
    'reaction': [(0, 988, .13), (.10, 1319, .20)],
    'message': [(0, 880, .20), (.08, 1175, .16)],
    'poll': [(0, 587, .14), (.12, 784, .14), (.24, 988, .20)],
    'connected': [(0, 523, .16), (.14, 659, .16), (.28, 784, .24)],
    'disconnected': [(0, 659, .16), (.14, 523, .16), (.28, 392, .24)],
}
for name, notes in CHIMES.items():
    frames = bytearray()
    for i in range(int((max(t+d for t, f, d in notes)+.06)*RATE)):
        t = i/RATE
        value = 0
        for start, freq, duration in notes:
            local = t-start
            if 0 <= local < duration:
                envelope = min(1, local/.008) * (1-local/duration)**2
                value += .19*envelope*(math.sin(2*math.pi*freq*local)+.15*math.sin(4*math.pi*freq*local))
        frames += struct.pack('<h', round(max(-.9, min(.9, value))*32767))
    with wave.open(str(Path(__file__).parent/(name+'.wav')), 'wb') as out:
        out.setparams((1,2,RATE,0,'NONE','not compressed')); out.writeframes(frames)

# Keep the reaction-specific sound design when regenerating all audio.
from generate_reactions import generate
generate()
