# FenOsa · GPL-3.0 · The pictures behind the setup of Windows and behind the window of the disk image for the Mac.
# Run after a change: python script/installer_art.py. Needs Pillow, NumPy and the fonts of Windows. The results are in res/installer.
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(__file__), "..", "res", "installer")
FONTS = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "Fonts")


def curve(a, b, c, steps=48):
    t = np.linspace(0, 1, steps)[:, None]
    return ((1 - t) ** 2 * np.array(a) + 2 * t * (1 - t) * np.array(b) + t ** 2 * np.array(c)).tolist()


# The wing of script/fenosa-icons.cpp, on a square of 610.
WING = [(x - 225, y - 215) for x, y in [
    (225, 823), (356, 349), *curve((356, 349), (391, 215), (529, 215)), (835, 215), (773, 302),
    *curve((773, 302), (738, 353), (671, 353)), (532, 353), *curve((532, 353), (501, 353), (492, 386)), (468, 470), (691, 470),
    (632, 552), *curve((632, 552), (598, 600), (541, 600)), (430, 600), (412, 660), *curve((412, 660), (377, 783), (225, 823))]]


def rgb(text):
    return np.array([int(text[i:i + 2], 16) for i in (1, 3, 5)], float)


def ramp(position, stops):
    """The colours of a gradient. stops: (place from 0 to 1, colour)."""
    places = [p for p, _ in stops]
    return np.stack([np.interp(position, places, [rgb(c)[i] for _, c in stops]) for i in range(3)], -1)


def grid(width, height):
    y, x = np.mgrid[0:height, 0:width].astype(float)
    return (x + .5) / width, (y + .5) / height


def mask(width, height, points):
    """Smooth edges: drawn four times as large."""
    big = Image.new("L", (width * 4, height * 4))
    ImageDraw.Draw(big).polygon([(x * 4, y * 4) for x, y in points], fill=255)
    return np.asarray(big.resize((width, height), Image.LANCZOS), float)[..., None] / 255


def wing(canvas, left, top, size, opacity=1.0, fade=None):
    height, width, _ = canvas.shape
    shape = mask(width, height, [(left + x * size / 610, top + y * size / 610) for x, y in WING])
    y, x = np.mgrid[0:height, 0:width].astype(float)
    along = np.clip(((x - left) / size + 1 - (y - top) / size) / 2, 0, 1)
    if fade is not None:
        shape = shape * fade[..., None]
    canvas[:] = canvas * (1 - shape * opacity) + ramp(along, [(0, "#1045ff"), (.52, "#157cff"), (1, "#53bcff")]) * shape * opacity


def glow(canvas, x, y, radius, colour, strength):
    height, width, _ = canvas.shape
    yy, xx = np.mgrid[0:height, 0:width].astype(float)
    near = np.exp(-(((xx - x) ** 2 + (yy - y) ** 2) / radius ** 2))[..., None] * strength
    canvas[:] = canvas * (1 - near) + rgb(colour) * near


def text(canvas, words, x, y, size, colour, font, anchor="ls"):
    image = Image.fromarray(np.clip(canvas, 0, 255).astype("uint8"))
    ImageDraw.Draw(image).text((x, y), words, font=ImageFont.truetype(os.path.join(FONTS, font), round(size)), fill=colour, anchor=anchor)
    canvas[:] = np.asarray(image, float)


def save(canvas, name, dpi=None):
    # Half a step of noise keeps a dark gradient from showing its steps.
    noise = np.random.default_rng(1).uniform(-.5, .5, canvas.shape[:2])[..., None]
    image = Image.fromarray(np.clip(canvas + noise + .5, 0, 255).astype("uint8"))
    image.save(os.path.join(OUT, name), optimize=True, **({"dpi": (dpi, dpi)} if dpi else {}))


def windows(width, height):
    """The whole window of the setup, 596 x 432 at 100 %."""
    s = width / 596
    u, v = grid(width, height)
    canvas = ramp(np.clip(u * .35 + v * .65, 0, 1), [(0, "#0f1220"), (1, "#141a30")])
    glow(canvas, 560 * s, 60 * s, 260 * s, "#1557e0", .34)
    glow(canvas, 600 * s, 330 * s, 210 * s, "#7a63ff", .16)
    # The large wing lies behind everything, and fades to the left where the text is.
    wing(canvas, 356 * s, 18 * s, 300 * s, .20, fade=np.clip((u - .60) / .34, 0, 1))
    wing(canvas, 36 * s, 34 * s, 40 * s)
    text(canvas, "Feno", 88 * s, 67 * s, 32 * s, "#f3f4ff", "seguisb.ttf")
    save(canvas, f"windows-{width}.png")


def mac(scale):
    """The window of the disk image, 640 x 440 points, of which about 420 are seen. Finder writes the names of the icons in black."""
    width, height = 640 * scale, 440 * scale
    u, v = grid(width, height)
    canvas = ramp(np.clip(u * .25 + v * .75, 0, 1), [(0, "#ffffff"), (.45, "#f3f6ff"), (1, "#dfe7fd")])
    glow(canvas, 60 * scale, 400 * scale, 260 * scale, "#8f7dff", .16)
    glow(canvas, 620 * scale, 40 * scale, 260 * scale, "#53bcff", .22)
    text(canvas, "Установка Feno", width / 2, 62 * scale, 28 * scale, "#12183a", "seguisb.ttf", "ms")
    text(canvas, "Перетащите значок в папку Applications", width / 2, 90 * scale, 15 * scale, "#4b5478", "segoeui.ttf", "ms")
    # Dots that grow into an arrow, between the icons at 170 and 470.
    y = 212
    shapes = [[(272 + d, y)] for d in (0, 13)]
    image = Image.new("L", (width * 4, height * 4))
    draw = ImageDraw.Draw(image)
    k = 4 * scale
    for (dot,), radius in zip(shapes, (2.2, 2.8)):
        draw.ellipse([(dot[0] - radius) * k, (dot[1] - radius) * k, (dot[0] + radius) * k, (dot[1] + radius) * k], fill=255)
    for a, b in (((299, y), (366, y)), ((366, y), (348, y - 18)), ((366, y), (348, y + 18))):
        draw.line([a[0] * k, a[1] * k, b[0] * k, b[1] * k], fill=255, width=round(6 * k))
        for x0, y0 in (a, b):
            draw.ellipse([(x0 - 3) * k, (y0 - 3) * k, (x0 + 3) * k, (y0 + 3) * k], fill=255)
    arrow = np.asarray(image.resize((width, height), Image.LANCZOS), float)[..., None] / 255
    canvas[:] = canvas * (1 - arrow) + ramp(np.clip((u - .42) / .15, 0, 1), [(0, "#8f7dff"), (1, "#157cff")]) * arrow
    # No certificate of Apple: the first start is refused, and this is where the way out is looked for.
    text(canvas, "Mac не открывает Feno? «Системные настройки» → «Конфиденциальность", width / 2, 370 * scale, 12 * scale, "#5c6588", "segoeui.ttf", "ms")
    text(canvas, "и безопасность» → «Всё равно открыть». Это нужно один раз.", width / 2, 387 * scale, 12 * scale, "#5c6588", "segoeui.ttf", "ms")
    save(canvas, "mac.png" if scale == 1 else "mac@2x.png", 72 * scale)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    # One for each usual setting of the screen: 100, 125, 150 and 200 %.
    for size in ((596, 432), (796, 576), (994, 720), (1272, 922)):
        windows(*size)
    for scale in (1, 2):
        mac(scale)
