#!/usr/bin/env python3
"""Makes two sounds in rootfs/overlay/usr/share/old-phone, both in the Australian rhythm:
  ring.wav      the ringing of an old wall telephone
  ringback.wav  what one hears while the other phone rings: 400, 425 and 450 Hz
A clapper strikes two brass gongs in turn, 33 times a second: 0.4 s on, 0.2 off, 0.4 on, 2 off.
The program that plays them repeats the file."""
import array, math, pathlib, random, wave
RATE, LENGTH = 24000, 3.0
random.seed(1)
# The tones of a gong: (times the lowest tone, loudness, seconds until it has faded to a third)
TONES = [(1, 1.0, .30), (1.006, .5, .26), (2.71, .7, .16), (2.73, .3, .15), (5.05, .35, .07), (7.9, .15, .03)]
GONGS = [1130.0, 1345.0]
out = [0.0] * int(RATE * LENGTH)
strikes = [start + i / 33.3 for start in (0.0, 0.6) for i in range(int(.4 * 33.3) + 1)]
for n, at in enumerate(strikes):
    low, force, first = GONGS[n % 2], random.uniform(.85, 1), int(at * RATE)
    for times, loud, fade in TONES:
        w, k = 2 * math.pi * low * times / RATE, math.exp(-1 / (fade * RATE))
        phase, a = random.uniform(0, .6), force * loud
        for i in range(min(int(5 * fade * RATE), len(out) - first)):
            out[first + i] += a * min(1, i / 12) * math.sin(phase + w * i)
            a *= k
    for i in range(60):    # the click of the clapper
        out[first + i] += force * .5 * random.uniform(-1, 1) * (1 - i / 60)
top = max(map(abs, out))
out = [math.tanh(1.8 * v / top) / math.tanh(1.8) * .8 for v in out]    # a little fuller, as it is a small loudspeaker
folder = pathlib.Path(__file__).resolve().parent.parent / 'rootfs/overlay/usr/share/old-phone'


def write(name, sound):
    with wave.open(str(folder / name), 'wb') as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(RATE)
        f.writeframes(array.array('h', [int(32767 * v) for v in sound]).tobytes())
    print(folder / name, (folder / name).stat().st_size, 'bytes')


write('ring.wav', out)
quiet = [0.0] * int(RATE * LENGTH)
for start in (0.0, 0.6):
    n = int(.4 * RATE)
    for i in range(n):    # soft at both ends, or it clicks
        soft = min(1, i / (.01 * RATE), (n - i) / (.01 * RATE))
        quiet[int(start * RATE) + i] = .08 * soft * sum(math.sin(2 * math.pi * hz * i / RATE) for hz in (400, 425, 450))
write('ringback.wav', quiet)
