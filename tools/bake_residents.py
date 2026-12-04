"""Build the game portraits with a C++ compiler and Pillow.

Each WebP contains nine yaw positions and five pitch positions for each
expression (disappointed, neutral, delighted, blink). The game interpolates
between the frames while keeping the portrait lighting baked.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from PIL import Image


NAMES = ("mia", "leo", "june", "ari", "noor", "mina", "owen", "pia")
FRAME_SIZE = 192
YAW_FRAMES = 9
PITCH_FRAMES = 5
EXPRESSIONS = 4


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("owners", choices=NAMES, nargs="*")
    parser.add_argument("--samples", type=int, default=24)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[1] / "res/residents")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    jobs = os.cpu_count() or 1
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp) / "bake"
        raw = Path(tmp) / "atlas.rgba"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++17", "-O3", "-pthread",
            str(Path(__file__).with_suffix(".cpp")), "-o", str(binary)
        ], check=True)
        for owner in args.owners or NAMES:
            subprocess.run([
                str(binary), str(NAMES.index(owner)), str(FRAME_SIZE),
                str(args.samples), str(jobs), str(raw)
            ], check=True)
            size = (FRAME_SIZE * YAW_FRAMES, FRAME_SIZE * PITCH_FRAMES * EXPRESSIONS)
            atlas = Image.frombytes("RGBA", size, raw.read_bytes())
            destination = args.output / f"{owner}.webp"
            with tempfile.NamedTemporaryFile(dir=args.output, suffix=".webp", delete=False) as staged:
                staged_path = Path(staged.name)
            try:
                atlas.save(staged_path, quality=89, method=6)
                staged_path.chmod(0o644)
                staged_path.replace(destination)
            finally:
                staged_path.unlink(missing_ok=True)
            print(f"Baked {owner}", flush=True)


if __name__ == "__main__":
    main()
