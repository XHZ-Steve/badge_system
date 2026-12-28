"""Generate the BadgeSystem application icon (PNG preview + multi-size Windows ICO)."""

from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter


ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "resources" / "app-icon"
SIZE = 1024


def rounded_mask(box: tuple[int, int, int, int], radius: int) -> Image.Image:
    mask = Image.new("L", (SIZE, SIZE), 0)
    ImageDraw.Draw(mask).rounded_rectangle(box, radius=radius, fill=255)
    return mask


def build_icon() -> Image.Image:
    canvas = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))

    # Calm professional blue with enough contrast to remain recognizable at 16 px.
    background = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    pixels = background.load()
    top = (31, 111, 235)
    bottom = (37, 183, 218)
    for y in range(64, 961):
        t = (y - 64) / 896
        color = tuple(round(top[i] * (1 - t) + bottom[i] * t) for i in range(3)) + (255,)
        for x in range(64, 961):
            pixels[x, y] = color
    canvas.alpha_composite(Image.composite(background, Image.new("RGBA", canvas.size),
                                            rounded_mask((64, 64, 960, 960), 218)))

    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle((80, 80, 944, 944), radius=202,
                           outline=(255, 255, 255, 42), width=10)

    # Lanyard + clip: a tiny visual cue that this is a badge-management tool.
    draw.line((416, 92, 478, 238), fill=(226, 245, 255, 238), width=42)
    draw.line((608, 92, 546, 238), fill=(226, 245, 255, 238), width=42)
    draw.rounded_rectangle((450, 180, 574, 284), radius=42,
                           fill=(13, 86, 181, 255), outline=(255, 255, 255, 215), width=16)

    # Soft depth without relying on detailed effects that disappear at small sizes.
    shadow = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rounded_rectangle((174, 246, 866, 820), radius=104,
                                             fill=(8, 45, 96, 118))
    shadow = shadow.filter(ImageFilter.GaussianBlur(28))
    canvas.alpha_composite(shadow)

    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle((154, 224, 846, 798), radius=104,
                           fill=(249, 253, 255, 255), outline=(255, 255, 255, 255), width=8)

    # Portrait glyph.
    draw.ellipse((224, 342, 430, 548), fill=(211, 235, 255, 255))
    draw.ellipse((283, 378, 371, 466), fill=(29, 117, 224, 255))
    draw.rounded_rectangle((250, 468, 404, 532), radius=32, fill=(29, 117, 224, 255))

    # Information lines: deliberately broad and asymmetric for clarity at 16/24 px.
    draw.rounded_rectangle((482, 354, 754, 406), radius=26, fill=(29, 117, 224, 255))
    draw.rounded_rectangle((482, 446, 770, 486), radius=20, fill=(158, 205, 244, 255))
    draw.rounded_rectangle((482, 520, 680, 560), radius=20, fill=(158, 205, 244, 255))
    draw.rounded_rectangle((224, 626, 724, 674), radius=24, fill=(211, 232, 247, 255))

    # Warm status dot distinguishes the product from generic contact-card icons.
    draw.ellipse((704, 636, 812, 744), fill=(255, 151, 53, 255),
                 outline=(255, 255, 255, 255), width=14)
    return canvas


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    icon = build_icon()
    preview = OUT_DIR / "badge-system-icon.png"
    windows_icon = OUT_DIR / "badge-system.ico"
    icon.save(preview, optimize=True)
    icon.save(windows_icon, format="ICO",
              sizes=[(16, 16), (20, 20), (24, 24), (32, 32),
                     (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)])
    print(preview)
    print(windows_icon)


if __name__ == "__main__":
    main()
