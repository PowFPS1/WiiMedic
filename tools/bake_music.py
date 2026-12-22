"""Packs a WAV loop into source/music.bin as 4-bit IMA ADPCM, mono.

Only needed when the music changes. The song is tools/menu_music.mmpz (LMMS).
To get a loop that carries its reverb over, render it twice in a row and cut
out the second pass.

    pip install numpy
    python tools/bake_music.py loop.wav      (needs ffmpeg)
"""
import os, subprocess, sys
import numpy as np

RATE = 32000
STEPS = [7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,
         130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,
         1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,
         5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,
         27086,29794,32767]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8]
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

raw = subprocess.run(["ffmpeg", "-v", "error", "-stream_loop", "2", "-i", sys.argv[1], "-ac", "1",
                      "-ar", str(RATE), "-f", "s16le", "-"], stdout=subprocess.PIPE, check=True).stdout
three = np.frombuffer(raw, "<i2")
n = len(three) // 3 & ~1
# the middle one of three, so resampling has no edges at the loop point
pcm = three[len(three) // 3:][:n].tolist()

pred, idx, codes, out = 0, 0, [], []


def encode(s):
    global pred, idx
    step, d = STEPS[idx], s - pred
    c = 8 if d < 0 else 0
    d = abs(d)
    diff = step >> 3
    if d >= step:      c |= 4; d -= step;      diff += step
    if d >= step >> 1: c |= 2; d -= step >> 1; diff += step >> 1
    if d >= step >> 2: c |= 1; diff += step >> 2
    pred = max(-32768, min(32767, pred - diff if c & 8 else pred + diff))
    idx = max(0, min(88, idx + INDEX[c & 7]))
    return c


for s in pcm[-2000:]:  # settle in on the end of the loop first
    encode(s)
start = (pred, idx)
for s in pcm:
    codes.append(encode(s))
    out.append(pred)
data = bytes(codes[i] << 4 | codes[i + 1] for i in range(0, n, 2))

with open(os.path.join(ROOT, "source", "music.bin"), "wb") as f:
    f.write(data)
with open(os.path.join(ROOT, "source", "music_data.h"), "w", newline="\n") as f:
    f.write("// made by tools/bake_music.py, don't edit by hand\n#ifndef MUSIC_DATA_H\n#define MUSIC_DATA_H\n\n"
            "#include <gccore.h>\n\n#define MUSIC_RATE        %d\n#define MUSIC_SAMPLES     %d\n"
            "#define MUSIC_START_PRED  %d\n#define MUSIC_START_INDEX %d\n\nextern const u8 music_bin[];\n\n#endif\n"
            % (RATE, n, *start))
a, b = np.array(pcm, float), np.array(out, float)
print(len(data), "bytes, %.2f s, noise %.0f dB below the music" % (n / RATE, 10 * np.log10((a**2).mean() / ((a - b)**2).mean())))
