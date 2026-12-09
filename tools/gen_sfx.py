#!/usr/bin/env python3
"""Synthesize crisp 8-bit chiptune & acoustic sound effects tuned for the E1 speaker (48kHz stereo)."""
import math
import random
import struct
import wave
from pathlib import Path

SR = 48000
ASSETS_SFX = Path(__file__).resolve().parent.parent / "assets" / "sfx"
ASSETS_AMBIENT = Path(__file__).resolve().parent.parent / "assets" / "ambient"


def save_wav(path: Path, samples):
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        buf = bytearray()
        for s in samples:
            v = max(-32767, min(32767, int(s * 28000)))
            buf.extend(struct.pack("<hh", v, v))
        w.writeframes(buf)


def sq(phase, duty=0.5):
    return 1.0 if (phase % 1.0) < duty else -1.0


def tri(phase):
    p = phase % 1.0
    return 4.0 * p - 1.0 if p < 0.5 else 3.0 - 4.0 * p


def note_tone(freq, dur, kind="sq", vol=0.5, decay=4.0, duty=0.5):
    n = int(SR * dur)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SR
        env = min(1.0, t / 0.004) * math.exp(-decay * t)
        phase += freq / SR
        if kind == "sq":
            val = sq(phase, duty)
        elif kind == "tri":
            val = tri(phase)
        else:
            val = math.sin(2 * math.pi * phase)
        out.append(val * env * vol)
    return out


def gen_click():
    return note_tone(1280, 0.035, "sq", 0.42, 48.0, 0.25) + note_tone(1760, 0.03, "sq", 0.30, 55.0, 0.25)


def gen_sonar():
    """Acoustic sonar bubbly resonant chirp."""
    n = int(SR * 0.32)
    out = []
    ph1 = ph2 = 0.0
    for i in range(n):
        t = i / SR
        # Rising bubbly chirp + shimmering overtone
        f1 = 520 + 680 * (0.5 - 0.5 * math.cos(math.pi * min(1.0, t / 0.22))) + 75 * math.sin(2 * math.pi * 24 * t)
        f2 = f1 * 1.5
        ph1 += f1 / SR
        ph2 += f2 / SR
        env = min(1.0, t / 0.01) * math.exp(-7.5 * t)
        out.append((0.65 * math.sin(2 * math.pi * ph1) + 0.35 * tri(ph2)) * env * 0.65)
    return out


def gen_egg_shake():
    return note_tone(420, 0.045, "tri", 0.45, 35.0) + [0.0] * int(SR * 0.03) + note_tone(560, 0.055, "sq", 0.38, 32.0, 0.3)


def gen_hatch():
    """Pop + triumphant 8-bit arpeggio."""
    pop = []
    ph = 0.0
    for i in range(int(SR * 0.08)):
        t = i / SR
        f = 320 + 1400 * (t / 0.08)
        ph += f / SR
        pop.append(math.sin(2 * math.pi * ph) * math.exp(-18 * t) * 0.6)
    arp = []
    for f in (523.25, 659.25, 783.99, 1046.5):
        arp.extend(note_tone(f, 0.075, "sq", 0.42, 8.0, 0.25))
    return pop + arp


def gen_rare():
    """Enchanted purple sparkle chime."""
    out = []
    for f in (659.25, 783.99, 987.77, 1318.5, 1567.98, 2093.0):
        out.extend(note_tone(f, 0.065, "sq", 0.36, 7.0, 0.2))
    return out


def gen_dragon():
    """Crystal Dragon legendary roar + majestic cosmic chord."""
    rng = random.Random(42)
    n = int(SR * 0.85)
    out = []
    ph_a = ph_b = 0.0
    lp = 0.0
    for i in range(n):
        t = i / SR
        # Tuned >= 180Hz fundamental + metallic harmonics so tiny speaker sounds epic!
        f = 240 - 70 * (t / 0.85) + 18 * math.sin(2 * math.pi * 16 * t)
        ph_a += f / SR
        ph_b += (f * 1.498) / SR
        noise = rng.uniform(-1, 1)
        lp = lp * 0.84 + noise * 0.16
        env = min(1.0, t / 0.06) * math.exp(-2.4 * max(0.0, t - 0.15))
        s = (0.45 * sq(ph_a, 0.35) + 0.30 * tri(ph_b) + 0.35 * lp) * env * 0.72
        out.append(s)
    # Add victorious legendary top notes
    chime = gen_rare()
    total = max(len(out), len(chime))
    res = [0.0] * total
    for i, v in enumerate(out):
        res[i] += v
    for i, v in enumerate(chime):
        if i + int(SR * 0.22) < total:
            res[i + int(SR * 0.22)] += v * 0.65
    return res


def gen_spark():
    """Spark Sprout rising fizzle hiss + tiny pop."""
    rng = random.Random(7)
    n = int(SR * 0.62)
    out = []
    prev = 0.0
    for i in range(n):
        t = i / SR
        wn = rng.uniform(-1.0, 1.0)
        hp = wn - 0.72 * prev
        prev = wn
        # Rising hiss then crisp tiny pop at end
        if t < 0.52:
            env = min(1.0, t / 0.08) * (0.35 + 0.65 * (t / 0.52))
            out.append(hp * env * 0.55)
        else:
            dt = t - 0.52
            out.append((hp * 0.6 + math.sin(2 * math.pi * 240 * dt) * 0.5) * math.exp(-28 * dt) * 0.7)
    return out


def gen_titan():
    """Moss Titan metallic bell clang."""
    n = int(SR * 0.42)
    out = []
    freqs = (340.0, 523.0, 892.0, 1380.0)
    amps = (0.45, 0.35, 0.22, 0.14)
    for i in range(n):
        t = i / SR
        env = min(1.0, t / 0.003) * math.exp(-6.5 * t)
        s = sum(a * math.sin(2 * math.pi * f * t) for f, a in zip(freqs, amps))
        out.append(s * env * 0.75)
    return out


def gen_chatter():
    """Playful 'Hmm!' nasal formant glide."""
    n = int(SR * 0.28)
    out = []
    ph = 0.0
    for i in range(n):
        t = i / SR
        f = 260 + 55 * math.sin(math.pi * t / 0.28) - 35 * (t / 0.28)
        ph += f / SR
        env = min(1.0, t / 0.02) * math.exp(-5.0 * max(0.0, t - 0.08))
        # Saw/nasal harmonic combo
        s = (
            0.5 * math.sin(2 * math.pi * ph)
            + 0.35 * math.sin(4 * math.pi * ph)
            + 0.22 * math.sin(6 * math.pi * ph)
            + 0.15 * math.sin(10 * math.pi * ph)
        )
        out.append(s * env * 0.52)
    return out


def gen_stealth_warn():
    """Echo Sentinel heartbeat thump + sonar ping."""
    beat1 = note_tone(195, 0.11, "tri", 0.65, 16.0)
    beat2 = note_tone(165, 0.14, "tri", 0.55, 14.0)
    ping = note_tone(880, 0.08, "sin", 0.25, 18.0)
    return beat1 + [0.0] * int(SR * 0.06) + [a + (ping[i] if i < len(ping) else 0.0) for i, a in enumerate(beat2)]


def gen_stealth_alert():
    """Echo Sentinel alert when noise crosses threshold!"""
    out = []
    for f in (980, 740, 1120, 620):
        out.extend(note_tone(f, 0.075, "sq", 0.55, 10.0, 0.4))
    return out


def gen_ai_start():
    return note_tone(660, 0.06, "sin", 0.42, 14.0) + note_tone(990, 0.09, "sin", 0.42, 12.0)


def gen_ai_end():
    return note_tone(880, 0.06, "sin", 0.38, 16.0) + note_tone(587, 0.09, "sin", 0.38, 14.0)


def gen_woodfish():
    """Crisp hollow wooden temple block knock (warm fundamental + crisp wooden tap attack)."""
    rng = random.Random(101)
    n = int(SR * 0.24)
    out = []
    for i in range(n):
        t = i / SR
        # Hollow wood cavity partials (610Hz + 1250Hz + 1890Hz + subtle mallet tap)
        attack = min(1.0, t / 0.0018)
        body = (
            0.62 * math.sin(2 * math.pi * 615.0 * t) * math.exp(-16.0 * t)
            + 0.34 * math.sin(2 * math.pi * 1245.0 * t + 0.4) * math.exp(-26.0 * t)
            + 0.18 * math.sin(2 * math.pi * 1920.0 * t + 1.1) * math.exp(-42.0 * t)
        )
        tap = rng.uniform(-1.0, 1.0) * math.exp(-240.0 * t) * 0.32
        out.append((body + tap) * attack * 0.85)
    return out


def gen_bowl():
    """Serene Tibetan singing bowl with gentle warm shimmer."""
    n = int(SR * 1.15)
    out = []
    for i in range(n):
        t = i / SR
        attack = min(1.0, t / 0.012)
        shimmer = 1.0 + 0.14 * math.sin(2 * math.pi * 3.8 * t)
        s = (
            0.52 * math.sin(2 * math.pi * 432.0 * t) * math.exp(-2.3 * t)
            + 0.28 * math.sin(2 * math.pi * 868.5 * t) * math.exp(-3.4 * t) * shimmer
            + 0.14 * math.sin(2 * math.pi * 1296.0 * t) * math.exp(-5.0 * t)
            + 0.08 * math.sin(2 * math.pi * 2160.0 * t) * math.exp(-8.5 * t)
        )
        out.append(s * attack * 0.72)
    return out


def gen_fly_flap():
    """Crisp upward retro wing flap."""
    n = int(SR * 0.09)
    out = []
    ph = 0.0
    for i in range(n):
        t = i / SR
        f = 340.0 + 520.0 * (t / 0.09)
        ph += f / SR
        env = min(1.0, t / 0.005) * math.exp(-22.0 * t)
        out.append(tri(ph) * env * 0.55)
    return out


def gen_fly_score():
    """Bright retro arcade score coin chime."""
    return note_tone(987.77, 0.055, "sq", 0.36, 16.0, 0.25) + note_tone(1318.51, 0.11, "sq", 0.36, 12.0, 0.25)


def gen_fly_hit():
    """Playful retro bonk on obstacle."""
    n = int(SR * 0.18)
    out = []
    ph = 0.0
    for i in range(n):
        t = i / SR
        f = 280.0 - 150.0 * (t / 0.18)
        ph += f / SR
        env = min(1.0, t / 0.004) * math.exp(-14.0 * t)
        out.append((0.6 * sq(ph, 0.4) + 0.4 * tri(ph * 0.5)) * env * 0.55)
    return out


def gen_fireworks():
    """Sparkling celebratory pixel fireworks (whoosh + golden cascade)."""
    rng = random.Random(77)
    n = int(SR * 0.95)
    out = [0.0] * n
    # Short rising whistle then pop + sparkles
    ph = 0.0
    for i in range(int(SR * 0.22)):
        t = i / SR
        f = 500.0 + 1800.0 * (t / 0.22)
        ph += f / SR
        out[i] += math.sin(2 * math.pi * ph) * 0.25 * (t / 0.22)
    pop_at = int(SR * 0.22)
    for i in range(pop_at, n):
        dt = (i - pop_at) / SR
        pop = rng.uniform(-1.0, 1.0) * math.exp(-16.0 * dt) * 0.50
        out[i] += pop
    for k, freq in enumerate((1046.5, 1318.5, 1567.98, 2093.0, 1760.0, 2349.3)):
        start = int(SR * (0.24 + k * 0.085))
        tone = note_tone(freq, 0.14, "sin", 0.28, 12.0)
        for j, v in enumerate(tone):
            if start + j < n:
                out[start + j] += v
    return out


def gen_vol_max():
    """Gentle bell ding when reaching volume limit."""
    return note_tone(1567.98, 0.075, "sin", 0.34, 24.0)


def gen_learn_ok():
    """Bright joyful emerald reward chime for correct learning answers."""
    return (
        note_tone(659.25, 0.06, "sq", 0.34, 15.0, 0.25)
        + note_tone(880.00, 0.06, "sq", 0.36, 14.0, 0.25)
        + note_tone(1318.51, 0.14, "sq", 0.40, 10.0, 0.25)
    )


def gen_learn_wrong():
    """Soft gentle wooden boop for try-again feedback (never harsh)."""
    return note_tone(330.0, 0.08, "tri", 0.38, 18.0) + note_tone(262.0, 0.12, "tri", 0.34, 16.0)


def gen_skin_unlock():
    """Upbeat retro arcade power-up fanfare for flyer skin unlock."""
    out = []
    for f, d in (
        (523.25, 0.07), (659.25, 0.07), (783.99, 0.07),
        (1046.50, 0.09), (783.99, 0.07), (1046.50, 0.20),
    ):
        out.extend(note_tone(f, d, "sq", 0.40, 9.0, 0.25))
    return out


def main():
    bank = {
        "click.wav": gen_click(),
        "sonar.wav": gen_sonar(),
        "egg_shake.wav": gen_egg_shake(),
        "hatch.wav": gen_hatch(),
        "rare.wav": gen_rare(),
        "dragon.wav": gen_dragon(),
        "spark.wav": gen_spark(),
        "titan.wav": gen_titan(),
        "chatter.wav": gen_chatter(),
        "stealth_warn.wav": gen_stealth_warn(),
        "stealth_alert.wav": gen_stealth_alert(),
        "ai_start.wav": gen_ai_start(),
        "ai_end.wav": gen_ai_end(),
        "woodfish.wav": gen_woodfish(),
        "bowl.wav": gen_bowl(),
        "fly_flap.wav": gen_fly_flap(),
        "fly_score.wav": gen_fly_score(),
        "fly_hit.wav": gen_fly_hit(),
        "fireworks.wav": gen_fireworks(),
        "vol_max.wav": gen_vol_max(),
        "learn_ok.wav": gen_learn_ok(),
        "learn_wrong.wav": gen_learn_wrong(),
        "skin_unlock.wav": gen_skin_unlock(),
    }
    for name, data in bank.items():
        save_wav(ASSETS_SFX / name, data)
    print(f"Generated {len(bank)} SFX WAVs in {ASSETS_SFX}")


if __name__ == "__main__":
    main()
