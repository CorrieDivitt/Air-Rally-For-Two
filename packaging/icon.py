# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the launcher's icon, a shuttlecock over clouds (our own drawing): draw(path). Needs Pillow, only on the PC that packs."""

from PIL import Image, ImageDraw

INK, WHITE, SKY, RED = (20, 40, 60, 255), (255, 255, 255, 255), (110, 214, 245, 255), (232, 34, 42, 255)
SIZE = 1024


def draw(path):
    icon = Image.new("RGBA", (SIZE, SIZE))
    ImageDraw.Draw(icon).rounded_rectangle((20, 20, 1004, 1004), 220, fill=SKY, outline=INK, width=44)
    inside, clouds = Image.new("L", (SIZE, SIZE)), Image.new("L", (SIZE, SIZE))
    ImageDraw.Draw(inside).rounded_rectangle((60, 60, 964, 964), 180, fill=255)
    pen = ImageDraw.Draw(clouds)
    for x, y, r in ((180, 900, 170), (420, 860, 190), (680, 900, 200), (900, 860, 170)):
        pen.ellipse((x - r, y - r, x + r, y + r), fill=255)
    icon.paste(WHITE, (0, 0), Image.composite(clouds, Image.new("L", (SIZE, SIZE)), inside))

    bird = Image.new("RGBA", (SIZE, SIZE))
    pen = ImageDraw.Draw(bird)
    skirt = [(400, 400), (850, 230), (850, 794), (400, 624)]
    pen.polygon(skirt, fill=WHITE)
    pen.line(skirt, fill=INK, width=40, joint="curve")
    for left, right in ((460, 370), (512, 512), (564, 654)):
        pen.line([(400, left), (850, right)], fill=INK, width=26)
    pen.line([(600, 325), (600, 699)], fill=INK, width=26)
    pen.ellipse((190, 390, 434, 634), fill=WHITE, outline=INK, width=40)
    pen.rectangle((350, 396, 430, 628), fill=RED, outline=INK, width=34)
    bird = bird.rotate(35, resample=Image.BICUBIC, center=(512, 512)).resize((880, 880), Image.LANCZOS)
    icon.alpha_composite(bird, (72, 40))
    icon.resize((256, 256), Image.LANCZOS).save(path, sizes=[(n, n) for n in (16, 24, 32, 48, 64, 128, 256)])
