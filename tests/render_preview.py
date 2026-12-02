# Aperçu des écrans de jeu sur iPhone 18 Pro Max, comparés à l'édition Android S24 Ultra.
import json, sys
from PIL import Image, ImageDraw, ImageFont
data = json.load(open(sys.argv[1]))
out = sys.argv[2]

def android(system, land):
    # Port direct de GameGeometry (Android 1.6.0), S24 Ultra 411 × 891 dp, cadre console actif.
    w, h = (891, 411) if land else (411, 891)
    top = 78; left = min(192, w * .2) if land else 24
    bottom = h - 24 if land else h - min(320, h * .4) - 12
    aw, ah = w - 2 * left, bottom - top
    if system in ('ds', '3ds'):
        side = land; gap = .025 if side else .06
        three = system == '3ds'
        ratio = (3 if side else 400 / 480) if three else (512 / 192 if side else 256 / 384)
        ratio *= (1 + gap) if side else 1 / (1 + gap)
        sw = min(aw, ah * ratio); sh = sw / ratio
        split = 400 / 720 if (three and side) else .5
        end = split / (1 + gap)
        return (sw * end, sh) if side else (sw, sh * end)
    ratio = {'gba': 1.5, 'gc': 4 / 3}[system]
    sw = min(aw, ah * ratio)
    return sw, sw / ratio

names = {'ds': 'Nintendo DS', '3ds': 'Nintendo 3DS', 'gba': 'Game Boy Advance', 'gc': 'GameCube'}
k = 0.5
try:
    font = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 15)
    small = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 12)
    title = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 24)
    tiny = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 9)
except Exception:
    font = small = title = tiny = ImageFont.load_default()

portraits = [d for d in data if not d['land']]
lands = [d for d in data if d['land']]
pw, ph = 440 * k, 956 * k
lw, lh = 956 * k, 440 * k
W = int(4 * (pw + 40) + 40)
H = int(90 + ph + 90 + 2 * (lh + 80) + 40)
img = Image.new('RGB', (W, H), '#0c0b0e')
d = ImageDraw.Draw(img)
d.text((40, 28), 'Astra Duo iPhone · écrans agrandis sur iPhone 18 Pro Max', font=title, fill='#f7eef1')
d.text((40, 60), 'Rouge : écran de jeu · Violet : écran tactile · contours : commandes tactiles. Entre parenthèses : taille sur l’édition Android S24 Ultra.', font=small, fill='#b7a3ab')

def phone(x0, y0, item):
    w, h = item['w'] * k, item['h'] * k
    d.rounded_rectangle([x0 - 6, y0 - 6, x0 + w + 6, y0 + h + 6], radius=26, fill='#2a2228')
    d.rounded_rectangle([x0, y0, x0 + w, y0 + h], radius=22, fill='#050506')
    if item['land']:
        d.rounded_rectangle([x0 + 9, y0 + h / 2 - 32, x0 + 26, y0 + h / 2 + 32], radius=9, fill='#000')
    else:
        d.rounded_rectangle([x0 + w / 2 - 32, y0 + 9, x0 + w / 2 + 32, y0 + 26], radius=9, fill='#000')
    for i, s in enumerate(item['screens']):
        x, y, sw, sh = [v * k for v in s]
        col = '#7f2f6f' if i == item['touch'] else '#b8283f'
        d.rectangle([x0 + x, y0 + y, x0 + x + sw, y0 + y + sh], fill=col)
    for c in item['controls']:
        x, y, cw, chh = [v * k for v in c['r']]
        box = [x0 + x, y0 + y, x0 + x + cw, y0 + y + chh]
        if c['s'] == 0 or c['s'] == 3:
            d.ellipse(box, outline='#e6c9d1', width=2)
        elif c['s'] == 2:
            cx, cy, a, t = x0 + x + cw / 2, y0 + y + chh / 2, cw / 2, cw * .17
            d.rectangle([cx - t, cy - a, cx + t, cy + a], outline='#e6c9d1', width=2)
            d.rectangle([cx - a, cy - t, cx + a, cy + t], outline='#e6c9d1', width=2)
        else:
            d.rounded_rectangle(box, radius=6, outline='#e6c9d1', width=2)
        if c['l'] and c['s'] in (0, 1):
            tw = d.textlength(c['l'], font=tiny)
            d.text((x0 + x + cw / 2 - tw / 2, y0 + y + chh / 2 - 6), c['l'], font=tiny, fill='#f4e3e8')
    mx, my, mw, mh = [v * k for v in item['menu']]
    d.ellipse([x0 + mx, y0 + my, x0 + mx + mw, y0 + my + mh], fill='#3a2a31')
    s = item['screens'][0]
    aw_, ah_ = android(item['system'], item['land'])
    gain = (s[2] * s[3]) / (aw_ * ah_)
    label = f"{names[item['system']]} · {s[2]:.0f} × {s[3]:.0f}"
    note = f"(Android : {aw_:.0f} × {ah_:.0f}) · surface ×{gain:.1f}"
    d.text((x0, y0 + h + 14), label, font=font, fill='#f7eef1')
    d.text((x0, y0 + h + 34), note, font=small, fill='#c98a99')

for i, item in enumerate(portraits):
    phone(40 + i * (pw + 40), 100, item)
y = 100 + ph + 80
for i, item in enumerate(lands):
    phone(40 + (i % 2) * (lw + 60), y + (i // 2) * (lh + 80), item)
img.save(out)
print(img.size)
