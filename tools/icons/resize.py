"""Create deterministic PNG sizes from the approved icon; requires Pillow."""
from pathlib import Path
from PIL import Image

root = Path(__file__).resolve().parents[2] / "resources" / "icons"
image = Image.open(root / "source" / "myhexeditor.png").convert("RGBA")
for size in (16, 24, 32, 48, 64, 128, 256, 512):
    directory = root / "hicolor" / f"{size}x{size}" / "apps"
    directory.mkdir(parents=True, exist_ok=True)
    image.resize((size, size), Image.Resampling.LANCZOS).save(directory / "myhexeditor.png")
