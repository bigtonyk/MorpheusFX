"""Fetch the two dry files D5's listening comparison needs from openly licensed recordings.

Drums are four bars of "Drums 140 Bpm" by Flavio Concini, released under the Public Domain Mark
1.0 on archive.org: a kit take with kick, snare and hats at performance density. Speech is an
excerpt of the LibriVox reading of Aristotle's Sophistical Refutations (W.A. Pickard-Cambridge's
translation, read by Geoffrey Edwards), which archive.org also holds as uncompressed 44.1 kHz
WAV; the excerpt is a stretch between two sentence pauses.

Both are cut here, mixed to mono, resampled to 48 kHz with a windowed sinc and written at the
same middle RMS the rig matches renders on, so a listening verdict is about the shifters and not
about the material's level. Nothing is time-stretched, pitch-processed or otherwise altered
between the recording and the file the rig reads. docs/Phase-4-S6-Listening.md §2 says what the
material has to be; sources/PROVENANCE.md cites both recordings.

    python listening/D5/fetch_sources.py

Downloads a 3.6 MB file whole and two HTTP ranges from a 90 MB one; writes sources/drums.wav and
sources/speech.wav, 16-bit PCM, mono, 48 kHz. The downloads are cached in sources/raw/.
"""

import math
import os
import struct
import urllib.request

import wavfile

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCES = os.path.join(HERE, "sources")
RAW = os.path.join(SOURCES, "raw")

DRUMS_URL = "https://archive.org/download/drums-140-bpm_20240918/Drums%20140%20bpm.wav"
DRUMS_BPM = 140.0
DRUMS_BARS = 4

SPEECH_URL = ("https://archive.org/download/desophisticiselenchis/"
              "desophisticiselenchis_01_aristotle_pdf557.wav")
SPEECH_AT = 300.0     # where in the chapter to look for a sentence boundary, in seconds
SPEECH_WINDOW = 30.0  # how much of it to fetch


def download(url, path):
    """Fetch a whole file once; a second run reuses it."""
    if not os.path.exists(path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with urllib.request.urlopen(url, timeout=120) as response, open(path, "wb") as out:
            out.write(response.read())
    return path


def fetch_range(url, start, count):
    span = f"bytes={start}-{start + count - 1}"
    request = urllib.request.Request(url, headers={"Range": span})
    with urllib.request.urlopen(request, timeout=120) as response:
        if response.status != 206:
            raise SystemExit(f"{url} ignored a range request; fetch the whole file instead")
        return response.read()


def wav_layout(header):
    """(sample rate, channels, bits, byte offset of the data, its size) from a WAV header."""
    if header[:4] != b"RIFF" or header[8:12] != b"WAVE":
        raise SystemExit("not a RIFF/WAVE header")
    position, layout = 12, None
    while position + 8 <= len(header):
        chunk = header[position:position + 4]
        size = struct.unpack("<I", header[position + 4:position + 8])[0]
        if chunk == b"fmt ":
            format_tag, channels, rate, _, _, bits = struct.unpack(
                "<HHIIHH", header[position + 8:position + 24])
            if format_tag != 1:
                raise SystemExit(f"expected PCM, got format tag {format_tag}")
            layout = (rate, channels, bits)
        if chunk == b"data" and layout is not None:
            return *layout, position + 8
        position += 8 + size + (size & 1)
    raise SystemExit("no fmt/data chunk pair in the header")


def first_onset(samples, rate, share=0.1):
    """Where the kit first sounds: a take can open on a little silence."""
    step = max(1, int(0.002 * rate))
    peak = max(abs(value) for value in samples) or 1.0
    for start in range(0, len(samples) - step, step):
        if max(abs(value) for value in samples[start:start + step]) > share * peak:
            return max(0, start - step)
    return 0


def fade_out(samples, count):
    """A raised-cosine fade, so an excerpt that ends while a hit is still ringing does not
    click."""
    count = min(count, len(samples))
    start = len(samples) - count
    for index in range(count):
        samples[start + index] *= 0.5 * (1.0 + math.cos(math.pi * (index + 1) / count))


def drums():
    """Four whole bars from the first hit, faded out at the cut."""
    path = download(DRUMS_URL, os.path.join(RAW, "drums-140-bpm.wav"))
    rate, samples = wavfile.read_wav(path)
    length = int(round(DRUMS_BARS * 4.0 * 60.0 / DRUMS_BPM * rate))
    start = first_onset(samples, rate)
    excerpt = samples[start:start + length]
    if len(excerpt) < length:
        raise SystemExit("the drum recording is shorter than the excerpt asked for")
    fade_out(excerpt, int(0.02 * rate))
    print(f"drums: {DRUMS_BARS} bars at {DRUMS_BPM:g} BPM from {start / rate:.3f} s")
    return rate, excerpt


def sentence_span(samples, rate, gate_share=0.02, pause=0.5, shortest=5.0, longest=15.0):
    """The first stretch of speech that sits between two pauses of at least `pause` seconds and
    runs 5-15 s, so the excerpt starts and ends in silence rather than mid-word."""
    step = int(0.01 * rate)
    envelope = [math.sqrt(sum(value * value for value in samples[i:i + step]) / step)
                for i in range(0, len(samples) - step, step)]
    gate = max(envelope) * gate_share
    runs, start = [], None
    for index, value in enumerate(envelope):
        if value > gate and start is None:
            start = index
        elif value <= gate and start is not None:
            runs.append((start * 0.01, index * 0.01))
            start = None
    if start is not None:
        runs.append((start * 0.01, len(envelope) * 0.01))

    gaps = [runs[i + 1][0] - runs[i][1] for i in range(len(runs) - 1)]
    for first in range(1, len(runs) - 1):
        if gaps[first - 1] < pause:
            continue
        for last in range(first, len(runs) - 1):
            span = runs[last][1] - runs[first][0]
            if span > longest:
                break
            if gaps[last] >= pause and span >= shortest:
                return runs[first][0], runs[last][1]
    raise SystemExit("no speech between two long pauses was found in the fetched window")


def speech():
    """A stretch of the reading between two sentence pauses, padded at each end."""
    rate, channels, bits, data_at = wav_layout(fetch_range(SPEECH_URL, 0, 4096))
    if (channels, bits) != (1, 16):
        raise SystemExit(f"expected 16-bit mono, got {channels} channels of {bits} bits")
    frame_bytes = channels * bits // 8
    first = int(SPEECH_AT * rate)
    raw = fetch_range(SPEECH_URL, data_at + first * frame_bytes,
                      int(SPEECH_WINDOW * rate) * frame_bytes)
    samples = [value / 32768.0 for (value,) in struct.iter_unpack("<h", raw)]
    start, stop = sentence_span(samples, rate)
    start = max(0, int(start * rate) - int(0.02 * rate))
    stop = min(len(samples), int(stop * rate) + int(0.10 * rate))
    print(f"speech: {start / rate + SPEECH_AT:.2f} s to {stop / rate + SPEECH_AT:.2f} s of the "
          f"chapter ({(stop - start) / rate:.2f} s)")
    return rate, samples[start:stop]


def resample(samples, in_rate, out_rate, half=24, beta=8.6, corner=0.94):
    """Kaiser-windowed sinc resampling: 48 taps, corner at 0.94 of the lower Nyquist and a
    window that puts the stopband near -80 dB, far below anything the comparison is listening
    for."""
    if in_rate == out_rate:
        return list(samples)

    def bessel(value):
        term, total, order = 1.0, 1.0, 1
        while True:
            term *= (value / (2 * order)) ** 2
            if term < 1e-12 * total:
                return total
            total += term
            order += 1

    divisor = math.gcd(int(out_rate), int(in_rate))
    up, down = int(out_rate) // divisor, int(in_rate) // divisor
    frequency = 0.5 * corner
    norm = bessel(beta)
    phases = []
    for phase in range(up):
        fraction = phase / up
        taps = []
        for offset in range(-half + 1, half + 1):
            distance = offset - fraction
            argument = 2.0 * frequency * distance
            if argument == 0.0:
                sinc = 1.0
            else:
                sinc = math.sin(math.pi * argument) / (math.pi * argument)
            window = bessel(beta * math.sqrt(max(0.0, 1.0 - (distance / half) ** 2))) / norm
            taps.append(2.0 * frequency * sinc * window)
        total = sum(taps)
        phases.append([tap / total for tap in taps])

    count = len(samples)
    out = [0.0] * int(round(count * up / down))
    for index in range(len(out)):
        base, phase = divmod(index * down, up)
        taps = phases[phase]
        low = base - half + 1
        if low >= 0 and low + 2 * half <= count:
            out[index] = sum(tap * samples[low + k] for k, tap in enumerate(taps))
        else:
            out[index] = sum(tap * samples[low + k] for k, tap in enumerate(taps)
                             if 0 <= low + k < count)
    return out


def main():
    os.makedirs(SOURCES, exist_ok=True)
    for name, (rate, samples) in (("drums", drums()), ("speech", speech())):
        if rate != wavfile.RATE:
            samples = resample(samples, rate, wavfile.RATE)
        path = os.path.join(SOURCES, f"{name}.wav")
        seconds, peak = wavfile.write_wav(path, samples)
        print(f"{path}: {seconds:.2f} s, 48 kHz mono, middle RMS {wavfile.TARGET_RMS:.3f}, "
              f"peak {peak:.2f}")


if __name__ == "__main__":
    main()
