"""Synthesise a stand-in pair for D5, for a machine with no network.

The session's real sources are two public-domain recordings, fetched by fetch_sources.py and
cited in sources/PROVENANCE.md; nothing here is what the comparison listens to. Drums are a kit
pattern with real transients and broadband noise, speech is the system voice reading two
sentences, and both are the weakest material the session can carry - they exist so a machine
with no network can still check that the rig and the sheet work end to end.

They are written into sources/standin/, never into sources/, so a run cannot overwrite the real
files.

    python listening/D5/make_sources.py

Writes sources/standin/drums.wav and sources/standin/speech.wav, 16-bit PCM, mono, 48 kHz.
"""

import math
import os
import random
import struct
import subprocess
import sys
import tempfile
import wave

from wavfile import TARGET_RMS, write_wav

RATE = 48000
HERE = os.path.dirname(os.path.abspath(__file__))
SOURCES = os.path.join(HERE, "sources", "standin")


def read_wav(path):
    """The system voice's output, checked rather than assumed: it can come back in another
    format."""
    with wave.open(path, "rb") as src:
        if src.getnchannels() != 1 or src.getsampwidth() != 2:
            raise SystemExit(f"{path}: expected 16-bit mono, got {src.getnchannels()} channels")
        if src.getframerate() != RATE:
            raise SystemExit(f"{path}: expected {RATE} Hz, got {src.getframerate()}")
        raw = src.readframes(src.getnframes())
    return [value / 32768.0 for (value,) in struct.iter_unpack("<h", raw)]


def noise_hit(length, decay, noise_level=1.0, tone=0.0, tone_level=0.0):
    """A high-passed noise burst under an exponential decay, with an optional sine body: a snare
    is that with the body, a hat without it. The first difference of white noise is a cheap
    high-pass, which is what puts a hat's brightness where a shifter's artefacts show."""
    out = []
    previous = 0.0
    for index in range(length):
        noise = random.random() * 2.0 - 1.0
        envelope = math.exp(-index / RATE * decay)
        value = noise_level * (noise - previous) * envelope
        previous = noise
        if tone_level:
            value += tone_level * math.sin(2.0 * math.pi * tone * index / RATE) * envelope
        out.append(value)
    return out


def drums(bars=3, bpm=100.0):
    """A kit pattern of whole bars: kick with a pitch envelope, snare with noise and body, hats
    as noise.

    Whole bars and not a round number of seconds: every voice in a bar ends inside it, so no hit
    is cut off at the end of the file. A cut leaves a step a listener would hear as an artefact
    of the material rather than of either shifter.
    """
    random.seed(20261201)
    beat = 60.0 / bpm
    bar = 4.0 * beat
    step = beat / 4.0  # sixteenths
    total = int(round(bars * bar * RATE))  # exact, so the file is whole bars to the sample
    mix = [0.0] * total

    def add(start, voice):
        offset = int(start * RATE)
        for index, value in enumerate(voice):
            if 0 <= offset + index < total:
                mix[offset + index] += value

    kicks = [
        0.9 * math.sin(2.0 * math.pi * (46.0 + 70.0 * math.exp(-i / RATE * 30.0)) * i / RATE)
        * math.exp(-i / RATE * 6.0)
        + 0.25 * (random.random() * 2.0 - 1.0) * math.exp(-i / RATE * 380.0)
        for i in range(int(0.38 * RATE))
    ]
    snares = noise_hit(int(0.30 * RATE), 14.0, noise_level=0.55, tone=185.0, tone_level=0.35)
    hats = noise_hit(int(0.12 * RATE), 45.0, noise_level=0.35)

    for index in range(bars):
        origin = index * bar
        for at in (0, 6, 10):
            add(origin + at * step + random.uniform(-0.003, 0.003), kicks)
        for at in (4, 12):
            add(origin + at * step + random.uniform(-0.003, 0.003), snares)
        for at in range(0, 16, 2):
            add(origin + at * step + random.uniform(-0.002, 0.002), hats)

    # Room: a little noise under everything, so the hats and snare never sit in digital silence.
    for index in range(total):
        mix[index] += 0.010 * (random.random() * 2.0 - 1.0)
    return mix


def trim_silence(samples, head=0.02, tail=0.10, threshold=0.003):
    """Drop the silence a synthesised read leaves at both ends, keeping a short pad so the file
    neither starts nor ends on a step."""
    first = next((i for i, value in enumerate(samples) if abs(value) > threshold), None)
    last = next((i for i, value in enumerate(reversed(samples))
                 if abs(value) > threshold), None)
    if first is None or last is None:
        raise SystemExit("the read came back silent")
    start = max(0, first - int(head * RATE))
    stop = min(len(samples), len(samples) - last + int(tail * RATE))
    return samples[start:stop]


SPEECH = (
    "The weather turned cold and the shore was quiet. "
    "Paul brought the boat around the point and waited for the swell to pass."
)


def speech():
    """Read by the system voice, trimmed of the read's silence, then scaled here."""
    raw = os.path.join(tempfile.gettempdir(), "morphfx-d5-speech-raw.wav")
    script = os.path.join(tempfile.gettempdir(), "morphfx-d5-speak.ps1")
    with open(script, "w", encoding="utf-8") as handle:
        handle.write(
            "Add-Type -AssemblyName System.Speech\n"
            "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer\n"
            "$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo("
            "48000, [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, "
            "[System.Speech.AudioFormat.AudioChannel]::Mono)\n"
            f"$s.SetOutputToWaveFile('{raw}', $fmt)\n"
            f"$s.Speak('{SPEECH}')\n"
            "$s.Dispose()\n"
        )
    subprocess.run(
        ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script],
        check=True,
    )
    os.remove(script)
    samples = trim_silence(read_wav(raw))
    os.remove(raw)
    return samples


def main():
    os.makedirs(SOURCES, exist_ok=True)
    for name, samples in (("drums", drums()), ("speech", speech())):
        path = os.path.join(SOURCES, f"{name}.wav")
        seconds, peak = write_wav(path, samples)
        print(f"{path}: {seconds:.2f} s, 48 kHz mono, middle RMS {TARGET_RMS:.3f}, "
              f"peak {peak:.2f}")
        if not 5.0 <= seconds <= 15.0:
            print(f"  note: {name} is outside the 5-15 s §2 asks for", file=sys.stderr)


if __name__ == "__main__":
    main()
