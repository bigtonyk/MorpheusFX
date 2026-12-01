"""Read PCM WAV files and write the session's dry files.

Both scripts that write a file into listening/D5/sources/ write it here, so the format and the
level rule cannot drift between them: 16-bit PCM, mono, 48 kHz, the middle of the buffer at
TARGET_RMS, and no sample above CEILING.
"""

import math
import struct
import wave
from array import array

RATE = 48000
TARGET_RMS = 0.0708  # -23 dBFS over the middle half, the level the rig matches renders to
CEILING = 0.89       # -1 dBFS: kept even where a peakier file would land above the target


def middle_rms(samples):
    """RMS over the middle half of the buffer: the window ShiftCompare matches renders on."""
    start, count = len(samples) // 4, len(samples) // 2
    chunk = samples[start:start + count]
    return math.sqrt(sum(value * value for value in chunk) / len(chunk))


def read_wav(path):
    """Any PCM WAV as (sample_rate, mono samples). Channels beyond the first are averaged."""
    with wave.open(path, "rb") as src:
        rate, channels, width = src.getframerate(), src.getnchannels(), src.getsampwidth()
        raw = src.readframes(src.getnframes())
    if width == 1:
        values = [(value - 128) / 128.0 for value in raw]
    elif width == 2:
        values = [value / 32768.0 for (value,) in struct.iter_unpack("<h", raw)]
    elif width == 3:
        values = [int.from_bytes(raw[i:i + 3], "little", signed=True) / 8388608.0
                  for i in range(0, len(raw), 3)]
    elif width == 4:
        values = [value / 2147483648.0 for (value,) in struct.iter_unpack("<i", raw)]
    else:
        raise SystemExit(f"{path}: {width * 8}-bit samples are not PCM")
    if channels > 1:
        values = [sum(values[i:i + channels]) / channels
                  for i in range(0, len(values), channels)]
    return rate, values


def write_wav(path, samples, rate=RATE):
    """16-bit mono PCM, scaled so the middle of the buffer sits at TARGET_RMS."""
    scale = TARGET_RMS / (middle_rms(samples) or 1.0)
    top = max(abs(value) for value in samples) or 1.0
    scale = min(scale, CEILING / top)
    pcm = array("h", [int(round(value * scale * 32767.0)) for value in samples])
    with wave.open(path, "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes(pcm.tobytes())
    return len(samples) / rate, top * scale
