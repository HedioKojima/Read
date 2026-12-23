#!/usr/bin/env python3
"""Generate the LeafRead application icon (res/app.ico) from vector-ish primitives."""
import math, os, sys
from PIL import Image, ImageDraw, ImageFilter

S = 1024

def cubic(p0, p1, p2, p3, n=48):
    out = []
    for i in range(1, n + 1):
        t = i / n
        u = 1 - t
        x = u*u*u*p0[0] + 3*u*u*t*p1[0] + 3*u*t*t*p2[0] + t*t*t*p3[0]
        y = u*u*u*p0[1] + 3*u*u*t*p1[1] + 3*u*t*t*p2[1] + t*t*t*p3[1]
        out.append((x, y))
    return out

def leaf_poly(cx, cy, scale, flip=False):
    # 24-grid leaf outline from icons.c
    pts = [(4, 20)]
    pts += cubic((4, 20), (4, 8.5), (11, 4), (21, 4))
    pts += cubic((21, 4), (21, 14), (15, 21), (4, 20))
    res = []
    for x, y in pts:
        x -= 12.5; y -= 12.0
        if flip: x = -x
        res.append((cx + x * scale, cy + y * scale))
    return res

def make_base():
    # rounded square with diagonal gradient
    grad = Image.new('RGB', (S, S))
    gd = ImageDraw.Draw(grad)
    c1 = (0x3B, 0x8C, 0x6D)
    c2 = (0x1C, 0x4A, 0x39)
    for y in range(S):
        for_x_t = y / (S - 1)
        gd.line([(0, y), (S, y)], fill=tuple(int(c1[i] + (c2[i] - c1[i]) * for_x_t) for i in range(3)))
    # diagonal soft light
    overlay = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    od.ellipse([-S*0.45, -S*0.6, S*0.75, S*0.5], fill=(255, 255, 255, 30))
    grad = Image.alpha_composite(grad.convert('RGBA'), overlay).convert('RGB')
    mask = Image.new('L', (S, S), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.225), fill=255)
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    out.paste(grad, (0, 0), mask)
    return out

def draw_icon():
    img = make_base()
    d = ImageDraw.Draw(img)
    sc = S / 24.0
    cx, cy = S * 0.5, S * 0.51
    # leaf body in warm paper white
    poly = leaf_poly(cx, cy, sc * 0.72)
    d.polygon(poly, fill=(0xF3, 0xFA, 0xF5, 255))
    # inner leaf vein in deep green
    vein = (0x2C, 0x6A, 0x53, 255)
    def P(x, y):
        return (cx + (x - 12.5) * sc * 0.72, cy + (y - 12.0) * sc * 0.72)
    d.line([P(4.4, 19.8), P(15.8, 8.8)], fill=vein, width=int(sc * 0.72 * 1.05))
    d.line([P(10.8, 13.4), P(10.8, 9.2)], fill=vein, width=int(sc * 0.72 * 0.85))
    d.line([P(13.2, 11.0), P(17.0, 11.0)], fill=vein, width=int(sc * 0.72 * 0.85))
    # small accent dot
    d.ellipse([S*0.705, S*0.235, S*0.775, S*0.305], fill=(0xFF, 0xD8, 0x66, 255))
    # subtle outer rim
    d.rounded_rectangle([2, 2, S - 3, S - 3], radius=int(S * 0.225), outline=(255, 255, 255, 46), width=6)
    return img

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'res/app.ico'
    os.makedirs(os.path.dirname(out) or '.', exist_ok=True)
    img = draw_icon()
    sizes = [16, 24, 32, 48, 64, 128, 256]
    frames = []
    for s in sizes:
        frames.append(img.resize((s, s), Image.LANCZOS))
    frames[-1].save(out, format='ICO', sizes=[(s, s) for s in sizes], append_images=frames[:-1])
    # also save a preview png (docs)
    os.makedirs('docs', exist_ok=True)
    img.resize((256, 256), Image.LANCZOS).save('docs/icon_preview.png')
    print('wrote', out)

if __name__ == '__main__':
    main()
