"""Writes the generated sounds, sprites and decals of the shooter (ADR 0069): the weapons' shots and reload, the
mech's charge and cannon, bullet impacts, the explosion, the creature's bite, footsteps on dirt and concrete, the
ambience of the outpost and of the facility, the music (an "explore" and a "combat" section in one clip), the
sprites of the muzzle flash, sparks and smoke, and the bullet-hole and scorch textures of the decals.

Everything is made here from numbers with fixed seeds, so it is the same on every machine and carries no
third-party licence. make_assets.py calls it; it also runs on its own:

    python samples/shooter/tools/make_effects.py
"""

import math
import random
import struct
import wave
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "assets"
RATE = 22050  # sound effects
MUSIC_RATE = 16000  # ambience and music, which carry little above 8 kHz
MUSIC_SECTION_SECONDS = 8.0  # "explore" from 0, "combat" from MUSIC_SECTION_SECONDS


# --- Files --------------------------------------------------------------------------------------------------


def write_wav(path, samples, rate=RATE):
    """Writes mono 16-bit samples, normalised to a peak of 0.9."""
    path.parent.mkdir(parents=True, exist_ok=True)
    peak = max(1e-6, max(abs(s) for s in samples))
    gain = 0.9 / peak
    with wave.open(str(path), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(rate)
        file.writeframes(b"".join(struct.pack("<h", int(round(32767 * s * gain))) for s in samples))


def write_png(path, size, function):
    """An RGBA image: `function(dx, dy)` returns (r, g, b, a) in [0, 1] for -1 <= dx, dy <= 1."""
    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    rows = []
    for y in range(size):
        row = bytearray(b"\x00")
        for x in range(size):
            dx = (x + 0.5) / size * 2 - 1
            dy = (y + 0.5) / size * 2 - 1
            row += bytes(int(255 * min(max(c, 0.0), 1.0)) for c in function(dx, dy))
        rows.append(bytes(row))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def write_text(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


# --- Sound helpers ------------------------------------------------------------------------------------------


def silence(seconds, rate=RATE):
    return [0.0] * int(seconds * rate)


def noise_burst(out, rng, start, seconds, decay, gain, smoothing=1.0, rate=RATE):
    """Adds noise from @p start (seconds) that falls by e every @p decay seconds; @p smoothing < 1 low-passes it."""
    low = 0.0
    first = int(start * rate)
    for k in range(int(seconds * rate)):
        if first + k >= len(out):
            break
        low += (rng.uniform(-1, 1) - low) * smoothing
        out[first + k] += gain * low * math.exp(-k / (decay * rate))


def tone(out, start, seconds, frequency, gain, decay=None, sweep=0.0, attack=0.002, rate=RATE):
    """Adds a sine from @p start whose frequency moves by @p sweep Hz per second, with a short attack."""
    phase = 0.0
    first = int(start * rate)
    length = int(seconds * rate)
    for k in range(length):
        if first + k >= len(out):
            break
        t = k / rate
        phase += 2 * math.pi * (frequency + sweep * t) / rate
        envelope = min(1.0, t / attack) if attack > 0 else 1.0
        envelope *= math.exp(-t / decay) if decay else math.sin(math.pi * k / length)
        out[first + k] += gain * envelope * math.sin(phase)


def loop(samples, fade_seconds, rate=RATE):
    """Crossfades the end into the start so the sound loops without a click."""
    fade = int(fade_seconds * rate)
    body = samples[:len(samples) - fade]
    for i in range(fade):
        t = i / fade
        body[i] = body[i] * t + samples[len(samples) - fade + i] * (1 - t)
    return body


# --- Sounds -------------------------------------------------------------------------------------------------


def shot(seconds, crack, thump, seed):
    """A gunshot: a bright crack, a low thump and a short rumbling tail."""
    rng = random.Random(seed)
    out = silence(seconds)
    noise_burst(out, rng, 0.0, 0.08, 0.012, 1.0)
    noise_burst(out, rng, 0.0, seconds, crack, 0.5, 0.15)
    tone(out, 0.0, 0.25, thump, 0.8, decay=0.05, sweep=-120.0)
    return out


def reload_sound():
    """The magazine out, the magazine in and the bolt."""
    rng = random.Random(41)
    out = silence(0.7)
    for start, pitch in ((0.05, 2400.0), (0.38, 1800.0), (0.55, 3000.0)):
        noise_burst(out, rng, start, 0.03, 0.006, 0.8)
        tone(out, start, 0.06, pitch, 0.3, decay=0.012)
    return out


def impact():
    """A bullet striking a hard surface: a tick and a short ricochet whine."""
    rng = random.Random(42)
    out = silence(0.3)
    noise_burst(out, rng, 0.0, 0.05, 0.008, 1.0)
    tone(out, 0.01, 0.25, 3200.0, 0.2, decay=0.06, sweep=-4000.0)
    return out


def explosion():
    """A boom that rolls off into rumble."""
    rng = random.Random(43)
    out = silence(2.2)
    noise_burst(out, rng, 0.0, 0.15, 0.03, 1.0, 0.5)
    noise_burst(out, rng, 0.0, 2.2, 0.5, 0.9, 0.03)
    tone(out, 0.0, 1.0, 55.0, 0.9, decay=0.3, sweep=-25.0)
    return out


def mech_charge():
    """The mech's cannons spinning up before a volley: a rising whine."""
    out = silence(0.55)
    tone(out, 0.0, 0.55, 220.0, 0.5, sweep=1600.0, attack=0.05)
    tone(out, 0.0, 0.55, 440.0, 0.25, sweep=3200.0, attack=0.05)
    return out


def bite():
    """The creature's snapping jaws over a short growl."""
    rng = random.Random(44)
    out = silence(0.45)
    tone(out, 0.0, 0.3, 95.0, 0.5, sweep=60.0, attack=0.03)
    noise_burst(out, rng, 0.0, 0.3, 0.15, 0.3, 0.08)
    noise_burst(out, rng, 0.28, 0.05, 0.01, 1.0)
    return out


def step(seed, brightness, seconds):
    """A footstep: a soft thud and the scuff of the surface (@p brightness 0 dull to 1 sharp)."""
    rng = random.Random(seed)
    out = silence(seconds)
    tone(out, 0.0, 0.08, 80.0, 0.6, decay=0.02)
    noise_burst(out, rng, 0.0, seconds, 0.03, 0.6, 0.05 + 0.5 * brightness)
    return out


def outpost_ambience(seconds=8.0, seed=51):
    """Evening wind in gusts with a distant bird now and then."""
    rng = random.Random(seed)
    out = []
    brown = 0.0
    low = 0.0
    for i in range(int(seconds * MUSIC_RATE)):
        brown = 0.995 * brown + rng.uniform(-1, 1) * 0.05
        low += (brown - low) * 0.1
        t = i / MUSIC_RATE
        out.append(low * (0.6 + 0.3 * math.sin(2 * math.pi * t / seconds) + 0.1 * math.sin(6 * math.pi * t / seconds)))
    for start in (1.3, 4.6, 6.2):
        for chirp in range(3):
            tone(out, start + chirp * 0.14, 0.09, 2600.0 + 200 * chirp, 0.08, sweep=3000.0, rate=MUSIC_RATE)
    return loop(out, 0.8, MUSIC_RATE)


def facility_ambience(seconds=8.0, seed=52):
    """The facility at night: a generator's hum, an electric buzz and crickets."""
    rng = random.Random(seed)
    out = []
    for i in range(int(seconds * MUSIC_RATE)):
        t = i / MUSIC_RATE
        hum = (0.5 * math.sin(2 * math.pi * 50 * t) + 0.25 * math.sin(2 * math.pi * 100 * t)
               + 0.1 * math.sin(2 * math.pi * 150 * t))
        out.append(0.4 * hum * (0.85 + 0.15 * math.sin(2 * math.pi * t / seconds)))
    t = rng.uniform(0.1, 0.4)
    while t < seconds - 0.3:
        for pulse in range(3):
            tone(out, t + pulse * 0.05, 0.03, 4200.0, 0.06, rate=MUSIC_RATE)
        t += rng.uniform(0.5, 1.0)
    return loop(out, 0.5, MUSIC_RATE)


CHORDS = [(220.0, 261.63, 329.63), (174.61, 220.0, 261.63), (130.81, 164.81, 196.0), (196.0, 246.94, 293.66)]


def music():
    """Two looping sections of four bars at 120 beats a minute on A minor, F, C and G: "explore", soft pads and
    an arpeggio, then "combat", the same chords over a driving bass, a kick and hats."""
    rng = random.Random(53)
    bar = MUSIC_SECTION_SECONDS / 4
    beat = bar / 4
    out = silence(2 * MUSIC_SECTION_SECONDS, MUSIC_RATE)
    for section in range(2):
        start = section * MUSIC_SECTION_SECONDS
        for index, chord in enumerate(CHORDS):
            at = start + index * bar
            for note in chord:
                tone(out, at, bar, note, 0.12, rate=MUSIC_RATE)
                tone(out, at, bar, note * 1.003, 0.08, rate=MUSIC_RATE)
            for eighth in range(8):
                note = chord[eighth % 3] * (2 if section == 0 else 1)
                tone(out, at + eighth * beat / 2, beat / 2, note, 0.1 if section == 0 else 0.06, decay=0.12,
                     rate=MUSIC_RATE)
            if section == 1:
                for eighth in range(8):
                    tone(out, at + eighth * beat / 2, beat / 2, chord[0] / 2, 0.3, decay=0.15, rate=MUSIC_RATE)
                for quarter in range(4):
                    tone(out, at + quarter * beat, 0.2, 60.0, 0.6, decay=0.05, sweep=-80.0, rate=MUSIC_RATE)
                    noise_burst(out, rng, at + quarter * beat + beat / 2, 0.05, 0.01, 0.15, rate=MUSIC_RATE)
    return out


SOUNDS = {
    "rifle_shot": lambda: shot(0.6, 0.12, 110.0, 31),
    "pistol_shot": lambda: shot(0.4, 0.07, 160.0, 32),
    "mech_cannon": lambda: shot(1.0, 0.3, 60.0, 33),
    "reload": reload_sound,
    "impact": impact,
    "explosion": explosion,
    "mech_charge": mech_charge,
    "bite": bite,
    "step_dirt": lambda: step(34, 0.1, 0.2),
    "step_concrete": lambda: step(35, 0.6, 0.15),
}
LONG_SOUNDS = {"ambience_outpost": outpost_ambience, "ambience_facility": facility_ambience, "music": music}


# --- Sprites and decals -------------------------------------------------------------------------------------


def smoothstep(edge0, edge1, x):
    t = min(max((x - edge0) / (edge1 - edge0), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def flash(dx, dy):
    """A star of the muzzle flash: a hot core with four rays."""
    r = math.hypot(dx, dy)
    rays = max(0.0, 1.0 - min(abs(dx), abs(dy)) * 6.0) * max(0.0, 1.0 - r)
    core = max(0.0, 1.0 - r * 2.2) ** 1.5
    return (1.0, 1.0, 1.0, min(1.0, core + 0.8 * rays))


def spark(dx, dy):
    return (1.0, 1.0, 1.0, max(0.0, 1.0 - math.hypot(dx, dy)) ** 3)


def smoke(dx, dy):
    """A soft puff with a lumpy edge."""
    r = math.hypot(dx, dy)
    lumps = 0.08 * math.sin(5 * math.atan2(dy, dx)) + 0.05 * math.sin(9 * math.atan2(dy, dx) + 1.0)
    return (0.9, 0.9, 0.9, smoothstep(1.0, 0.2, r + lumps) ** 1.4)


def bullet_holes(dx, dy):
    """A 2 x 2 atlas of bullet holes: a dark hole in a ring of cracked, chipped surface."""
    column, row = int(dx >= 0), int(dy >= 0)
    x, y = (dx - (0.5 if column else -0.5)) * 2, (dy - (0.5 if row else -0.5)) * 2
    variant = column + 2 * row
    angle = math.atan2(y, x)
    r = math.hypot(x, y) * (1.0 + 0.12 * math.sin(angle * (5 + variant) + variant))
    hole = smoothstep(0.22, 0.12, r)
    chip = smoothstep(0.75, 0.3, r) * (0.55 + 0.45 * max(0.0, math.sin(angle * (7 + 2 * variant) + 2 * variant)))
    shade = 0.05 * hole + 0.3 * (1 - hole)
    return (shade, shade * 0.95, shade * 0.9, max(hole, 0.8 * chip))


def scorch(dx, dy):
    angle = math.atan2(dy, dx)
    r = math.hypot(dx, dy) * (1.0 + 0.15 * math.sin(angle * 6) + 0.08 * math.sin(angle * 11 + 2))
    return (0.05, 0.045, 0.04, smoothstep(1.0, 0.25, r) ** 1.2)


def decal_material(name, texture, colour, columns, rows, roughness):
    return f"""{{
  "format": "illusion.material",
  "version": 2,
  "shader": "builtin:/shader/decal",
  "material": {{
    "name": "{name}"
  }},
  "parameters": {{
    "baseColorTexture": "{texture}",
    "baseColorFactor": {colour},
    "roughnessFactor": {roughness},
    "atlasColumns": {columns},
    "atlasRows": {rows}
  }}
}}
"""


def write_effects(root=ROOT):
    for name, make in SOUNDS.items():
        write_wav(root / "audio" / f"{name}.wav", make())
    for name, make in LONG_SOUNDS.items():
        write_wav(root / "audio" / f"{name}.wav", make(), MUSIC_RATE)
    for name, function, size in (("flash", flash, 64), ("spark", spark, 32), ("smoke", smoke, 64),
                                 ("bullet_holes", bullet_holes, 128), ("scorch", scorch, 64)):
        write_png(root / "textures" / f"{name}.png", size, function)
    write_text(root / "materials" / "bullet_hole.material",
               decal_material("Bullet Hole", "assets:/textures/bullet_holes.png", "[1.0, 1.0, 1.0, 1.0]", 2, 2, 0.9))
    write_text(root / "materials" / "scorch.material",
               decal_material("Scorch", "assets:/textures/scorch.png", "[1.0, 1.0, 1.0, 0.9]", 1, 1, 1.0))


if __name__ == "__main__":
    write_effects()
