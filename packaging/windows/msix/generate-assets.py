#!/usr/bin/env python3
"""Generate the MSIX tile/logo PNGs from the existing LangPlayer icon.

    python3 packaging/windows/msix/generate-assets.py [--icon PATH] [--out DIR]

Defaults: --icon resources/langplayer.png (repo root relative to this file),
--out packaging/windows/msix/assets. Needs Pillow (pip install Pillow).

Sizes follow Microsoft's app-icon guidance: a base size per manifest entry
plus scale-200 / scale-400 variants and unplated target-size variants for
the 44x44 app-list icon. Wide310x150 is the square icon centred on a
transparent 310x150 canvas (no stretching).
"""
import argparse
import pathlib
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("Pillow is required: pip install Pillow")

# (filename, width, height)
ASSETS = [
    ("StoreLogo.png", 50, 50),
    ("StoreLogo.scale-200.png", 100, 100),
    ("StoreLogo.scale-400.png", 200, 200),
    ("Square44x44Logo.png", 44, 44),
    ("Square44x44Logo.scale-200.png", 88, 88),
    ("Square44x44Logo.scale-400.png", 176, 176),
    ("Square71x71Logo.png", 71, 71),
    ("Square71x71Logo.scale-200.png", 142, 142),
    ("Square150x150Logo.png", 150, 150),
    ("Square150x150Logo.scale-200.png", 300, 300),
    ("Square150x150Logo.scale-400.png", 600, 600),
    ("Square310x310Logo.png", 310, 310),
    ("Square310x310Logo.scale-200.png", 620, 620),
    ("Wide310x150Logo.png", 310, 150),
    ("Wide310x150Logo.scale-200.png", 620, 300),
    # 300x300 is also the app-tile icon Partner Center asks for in the listing.
    ("AppTile300.png", 300, 300),
]
# Unplated target sizes for taskbar / Alt-Tab / context menus.
TARGET_SIZES = [16, 24, 32, 48, 256]


def render(icon: Image.Image, width: int, height: int) -> Image.Image:
    side = min(width, height)
    scaled = icon.resize((side, side), Image.LANCZOS)
    if (width, height) == (side, side):
        return scaled
    canvas = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    canvas.alpha_composite(scaled, ((width - side) // 2, (height - side) // 2))
    return canvas


def main() -> int:
    here = pathlib.Path(__file__).resolve().parent
    repo = here.parents[2]
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--icon", default=str(repo / "resources" / "langplayer.png"))
    ap.add_argument("--out", default=str(here / "assets"))
    args = ap.parse_args()

    icon_path = pathlib.Path(args.icon)
    if not icon_path.is_file():
        sys.exit(f"icon not found: {icon_path}")
    icon = Image.open(icon_path).convert("RGBA")
    if icon.width != icon.height:
        side = min(icon.size)
        icon = icon.crop(((icon.width - side) // 2, (icon.height - side) // 2,
                          (icon.width + side) // 2, (icon.height + side) // 2))
    if icon.width < 620:
        print(f"warning: source icon is {icon.width}px; 620px+ recommended "
              "so the scale-200 large tile is not upscaled", file=sys.stderr)

    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    jobs = list(ASSETS) + [
        (f"Square44x44Logo.targetsize-{n}_altform-unplated.png", n, n)
        for n in TARGET_SIZES
    ]
    for name, w, h in jobs:
        render(icon, w, h).save(out / name)
        print(f"{name} {w}x{h}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
