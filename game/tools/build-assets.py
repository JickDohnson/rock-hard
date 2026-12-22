"""Copy YARG's gameplay textures and sound effects into the game, resized for the web.

    python tools/build-assets.py

Textures become WebP (alpha kept) in Bridge/wwwroot/assets/tex/, sounds go to assets/sfx/.
Source: vendor/YARG (YARG, LGPL-3.0; see licenses.txt). Models: tools/build-assets.mjs.
"""
import os
import shutil
import subprocess
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ART = ROOT / "vendor" / "YARG" / "Assets" / "Art" / "Textures" / "Gameplay"
SFX = ROOT / "vendor" / "YARG" / "Assets" / "StreamingAssets" / "sfx"
OUT = ROOT / "Bridge" / "wwwroot" / "assets"

# source path -> (output name, max size)
TEXTURES = {
    "Notes/Circular/NormalNote.png": ("note", 512),
    "Notes/Circular/NormalNoteEmission.png": ("note-emission", 256),
    "Notes/Circular/NormalNoteInverted.png": ("note-inverted", 512),
    "Notes/Circular/StarpowerNote.png": ("star-note", 512),
    "Notes/Circular/StarpowerNoteInverted.png": ("star-note-inverted", 512),
    "Notes/Circular/OpenNote.png": ("open-note", 512),
    "Notes/Sustain.png": ("sustain", 128),
    "Notes/SustainGlow.png": ("sustain-glow", 128),
    "Notes/OpenSustain.png": ("open-sustain", 256),
    "Frets/CircularFret.png": ("fret", 512),
    "Particles/FretHit_Flash.png": ("hit-flash", 256),
    "Particles/FretHit_Ring.png": ("hit-ring", 256),
    "Particles/FretHit_Big.png": ("hit-big", 256),
    "Particles/FretHit_Shard1.png": ("hit-shard1", 128),
    "Particles/FretHit_Shard2.png": ("hit-shard2", 128),
    "Particles/FlameParticles.png": ("flame", 256),
    "Particles/Sparks.png": ("sparks", 256),
    "Particles/Sparkle.png": ("sparkle", 128),
    "Particles/Smoke.png": ("smoke", 128),
    "Track/Lane.png": ("lane", 256),
    "Track/SidePattern_Default.png": ("side-pattern", 256),
    "Track/SmallPattern_Default.png": ("small-pattern", 256),
    "Track/Fade_Default.png": ("fade", 256),
    "Track/TrackTrim.png": ("track-trim", 256),
    "Track/Starpower_Default.png": ("starpower-track", 256),
    "Track/ComboMeter_Background.png": ("combo-bg", 256),
    "Track/ComboMeter_Fill.png": ("combo-fill", 256),
    "Track_Combo_Sunburst.png": ("sunburst", 512),
    "Track_Combo_Sunburst_SP.png": ("sunburst-sp", 512),
    "RockMeterRing.png": ("rock-ring", 512),
    "RockMeterNeedle.png": ("rock-needle", 512),
    "MeterFill.png": ("meter-fill", 256),
    "ScoreBox/ScoreBox.png": ("score-box", 512),
    "ScoreBox/Star_white.png": ("star", 128),
    "ScoreBox/StarProgressEmpty.png": ("star-empty", 128),
    "ScoreBox/StarProgressFill.png": ("star-fill", 128),
    "ScoreBox/StarProgressGold.png": ("star-gold", 128),
}

SOUNDS = [
    "note_miss.ogg", "overstrum_1.wav", "overstrum_2.wav", "overstrum_3.wav", "overstrum_4.wav",
    "starpower_award.ogg", "starpower_deploy.ogg", "starpower_ready.opus", "starpower_release.ogg",
    "star.wav", "star_gold.wav",
]


def main() -> None:
    tex = OUT / "tex"
    tex.mkdir(parents=True, exist_ok=True)
    total = 0
    for src, (name, size) in TEXTURES.items():
        p = ART / src
        if not p.exists():
            print(f"missing {src}")
            continue
        im = Image.open(p).convert("RGBA")
        im.thumbnail((size, size), Image.LANCZOS)
        dest = tex / f"{name}.webp"
        im.save(dest, "WEBP", quality=88, method=6)
        total += dest.stat().st_size
    print(f"{len(TEXTURES)} textures -> assets/tex ({total // 1024} KB)")

    # Sounds become MP3: the one format every browser decodes (Safari included).
    sfx = OUT / "sfx"
    if sfx.exists():
        shutil.rmtree(sfx)
    sfx.mkdir(parents=True)
    ffmpeg = "ffmpeg"
    total = 0
    for name in SOUNDS:
        dest = sfx / (Path(name).stem + ".mp3")
        subprocess.run([ffmpeg, "-v", "error", "-y", "-i", str(SFX / name), "-ac", "2", "-ar", "44100",
                        "-codec:a", "libmp3lame", "-q:a", "4", str(dest)], check=True)
        total += dest.stat().st_size
    print(f"{len(SOUNDS)} sounds -> assets/sfx as MP3 ({total // 1024} KB)")


if __name__ == "__main__":
    main()
