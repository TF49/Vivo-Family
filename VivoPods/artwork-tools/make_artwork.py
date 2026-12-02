"""Generates the earbud and case artwork in a few styles and colours, plus a comparison sheet.

Artwork contract (see Source/Gui/Widget/DeviceScene.cpp):
  - Bud: 60x104, the left earbud seen from the front, ear tip towards +x, head centred at (30, 27).
  - Case: 120x100, the opened lid and cradle in CaseBack, the front shell in CaseFront. The slots
    are centred at x 38 and 82; the front shell begins at y 42.
"""
import io
import os
import sys

import resvg_py
from PIL import Image, ImageDraw, ImageFont

COLOURS = {
    # name: (light, mid, shade, edge, tip-light, tip-dark, cradle-light, cradle-dark, led)
    'white': ('#FFFFFF', '#F2F4F7', '#CDD3DB', '#C2C8D0', '#8C949E', '#454B53', '#3B4048', '#1E2126', '#5FD48A'),
    'black': ('#4A4E55', '#2B2E33', '#141518', '#0E0F11', '#6C727B', '#2A2D32', '#3A3E45', '#121315', '#5FD48A'),
    'blue':  ('#F3F8FD', '#D9E8F6', '#A9C5E2', '#9DB9D6', '#8A97A6', '#47515D', '#3B4450', '#1D232B', '#5FD48A'),
}


def bud(style, c, p):
    light, mid, shade, edge, tip_l, tip_d = c[:6]
    if style == 'glossy':
        return f'''<svg xmlns="http://www.w3.org/2000/svg" width="60" height="104" viewBox="0 0 60 104">
  <defs>
    <linearGradient id="{p}body" x1="0.1" y1="0" x2="0.9" y2="1">
      <stop offset="0" stop-color="{light}"/><stop offset="0.55" stop-color="{mid}"/><stop offset="1" stop-color="{shade}"/>
    </linearGradient>
    <linearGradient id="{p}stem" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="{light}"/><stop offset="0.45" stop-color="{mid}"/><stop offset="1" stop-color="{shade}"/>
    </linearGradient>
    <radialGradient id="{p}tip" cx="0.35" cy="0.3" r="0.8">
      <stop offset="0" stop-color="{tip_l}"/><stop offset="1" stop-color="{tip_d}"/>
    </radialGradient>
    <linearGradient id="{p}gloss" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#FFFFFF" stop-opacity="0.95"/><stop offset="1" stop-color="#FFFFFF" stop-opacity="0"/>
    </linearGradient>
  </defs>
  <path d="M21 40 C21 38 24 37 30 37 C36 37 39 38 39 40 L37.5 82 C37.3 86.5 34 89 30 89 C26 89 22.7 86.5 22.5 82 Z" fill="url(#{p}stem)" stroke="{edge}" stroke-width="1"/>
  <ellipse cx="30" cy="85.5" rx="5.2" ry="2.2" fill="#B8BEC6" opacity="0.9"/>
  <path d="M28 5 C44 4 55 13 55 27 C55 40 45 48 31 48 C16 48 5 41 5 27 C5 14 14 5 28 5 Z" fill="url(#{p}body)" stroke="{edge}" stroke-width="1"/>
  <path d="M44 15 C52 15 57 21 57 28 C57 35 52 40 45 40 C39 40 36 35 36 28 C36 21 39 15 44 15 Z" fill="url(#{p}tip)"/>
  <ellipse cx="43" cy="22" rx="4" ry="2.6" fill="#FFFFFF" opacity="0.28"/>
  <path d="M10 22 C12 12 20 8 28 8 C22 11 15 15 12 24 Z" fill="url(#{p}gloss)"/>
  <rect x="24" y="44" width="2.4" height="34" rx="1.2" fill="#FFFFFF" opacity="0.55"/>
  <ellipse cx="20" cy="35" rx="2.6" ry="1.7" fill="{tip_d}" opacity="0.45"/>
</svg>'''
    # flat
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="60" height="104" viewBox="0 0 60 104">
  <path d="M21 40 C21 38 24 37 30 37 C36 37 39 38 39 40 L37.5 82 C37.3 86.5 34 89 30 89 C26 89 22.7 86.5 22.5 82 Z" fill="{mid}"/>
  <path d="M30 37 C36 37 39 38 39 40 L37.5 82 C37.3 86.5 34 89 30 89 Z" fill="{shade}" opacity="0.45"/>
  <ellipse cx="30" cy="85.5" rx="5" ry="2" fill="{shade}"/>
  <path d="M28 5 C44 4 55 13 55 27 C55 40 45 48 31 48 C16 48 5 41 5 27 C5 14 14 5 28 5 Z" fill="{light}"/>
  <path d="M55 27 C55 40 45 48 31 48 C16 48 5 41 5 27 C14 36 40 38 55 27 Z" fill="{shade}" opacity="0.4"/>
  <path d="M44 15 C52 15 57 21 57 28 C57 35 52 40 45 40 C39 40 36 35 36 28 C36 21 39 15 44 15 Z" fill="{tip_d}"/>
  <ellipse cx="43.5" cy="23" rx="3.2" ry="2.2" fill="#FFFFFF" opacity="0.22"/>
  <ellipse cx="19" cy="16" rx="6" ry="3" fill="#FFFFFF" opacity="0.7"/>
</svg>'''


def case_back(style, c, p):
    light, mid, shade, edge = c[:4]
    cr_l, cr_d = c[6], c[7]
    if style == 'glossy':
        return f'''<svg xmlns="http://www.w3.org/2000/svg" width="120" height="100" viewBox="0 0 120 100">
  <defs>
    <linearGradient id="{p}lid" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="{light}"/><stop offset="1" stop-color="{shade}"/>
    </linearGradient>
    <linearGradient id="{p}cradle" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="{cr_l}"/><stop offset="1" stop-color="{cr_d}"/>
    </linearGradient>
  </defs>
  <path d="M4 42 C4 22 27 9 60 9 C93 9 116 22 116 42 Z" fill="url(#{p}lid)" stroke="{edge}" stroke-width="1"/>
  <path d="M12 42 C13 27 33 16 60 16 C87 16 107 27 108 42 Z" fill="{cr_d}"/>
  <ellipse cx="60" cy="24" rx="20" ry="5" fill="#FFFFFF" opacity="0.06"/>
  <path d="M6 36 C6 34 8 33 10 33 H110 C112 33 114 34 114 36 V46 H6 Z" fill="url(#{p}cradle)"/>
  <ellipse cx="38" cy="40" rx="14.5" ry="5" fill="#0D0F11"/>
  <ellipse cx="82" cy="40" rx="14.5" ry="5" fill="#0D0F11"/>
</svg>'''
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="120" height="100" viewBox="0 0 120 100">
  <path d="M4 42 C4 22 27 9 60 9 C93 9 116 22 116 42 Z" fill="{mid}"/>
  <path d="M12 42 C13 27 33 16 60 16 C87 16 107 27 108 42 Z" fill="{cr_d}"/>
  <path d="M6 36 C6 34 8 33 10 33 H110 C112 33 114 34 114 36 V46 H6 Z" fill="{cr_l}"/>
  <ellipse cx="38" cy="40" rx="14.5" ry="5" fill="{cr_d}"/>
  <ellipse cx="82" cy="40" rx="14.5" ry="5" fill="{cr_d}"/>
</svg>'''


def case_front(style, c, p, with_led=True):
    light, mid, shade, edge = c[:4]
    led = c[8]
    # The application draws the status light itself, so it can go dark and flash.
    led_dot = f'\n  <circle cx="60" cy="62" r="2.4" fill="{led}"/>' if with_led else ''
    led_halo = f'\n  <circle cx="60" cy="62" r="5" fill="{led}" opacity="0.18"/>' if with_led else ''
    led_glossy = led_dot + led_halo
    led_flat = led_dot
    dark = light.upper() < '#8'  # black: softer highlights, or it reads as metal
    spec = 0.35 if dark else 1.0
    gloss_line = 0.12 if dark else 0.35
    flat_gloss = 0.18 if dark else 0.6
    # A pebble: a flat seam on top, the sides rounding into a full oval bottom.
    shell = 'M3 42 H117 C117 58 116 70 111 79 C105 89 88 94 60 94 C32 94 15 89 9 79 C4 70 3 58 3 42 Z'
    if style == 'glossy':
        return f'''<svg xmlns="http://www.w3.org/2000/svg" width="120" height="100" viewBox="0 0 120 100">
  <defs>
    <linearGradient id="{p}shell" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="{light}"/><stop offset="0.45" stop-color="{mid}"/><stop offset="1" stop-color="{shade}"/>
    </linearGradient>
    <radialGradient id="{p}spec" cx="0.32" cy="0.22" r="0.55">
      <stop offset="0" stop-color="#FFFFFF" stop-opacity="0.9"/><stop offset="1" stop-color="#FFFFFF" stop-opacity="0"/>
    </radialGradient>
    <linearGradient id="{p}rim" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="{shade}"/><stop offset="0.5" stop-color="{light}"/><stop offset="1" stop-color="{shade}"/>
    </linearGradient>
  </defs>
  <path d="{shell}" fill="url(#{p}shell)" stroke="{edge}" stroke-width="1"/>
  <path d="{shell}" fill="url(#{p}spec)" opacity="{spec}"/>
  <rect x="3.5" y="41.5" width="113" height="3" rx="1.5" fill="url(#{p}rim)"/>
  <path d="M12 80 C20 89 38 92 60 92 C82 92 100 89 108 80 C100 88 82 91 60 91 C38 91 20 88 12 80 Z" fill="#FFFFFF" opacity="{gloss_line}"/>{led_glossy}
</svg>'''
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="120" height="100" viewBox="0 0 120 100">
  <defs><clipPath id="{p}clip"><path d="{shell}"/></clipPath></defs>
  <path d="{shell}" fill="{light}"/>
  <g clip-path="url(#{p}clip)">
    <ellipse cx="60" cy="104" rx="70" ry="24" fill="{shade}" opacity="0.5"/>
    <rect x="0" y="42" width="120" height="2.5" fill="{mid}"/>
    <rect x="12" y="50" width="34" height="5" rx="2.5" fill="#FFFFFF" opacity="{flat_gloss}"/>
  </g>{led_flat}
</svg>'''


def write_set(out_dir, style, colour, with_led=True):
    c = COLOURS[colour]
    os.makedirs(out_dir, exist_ok=True)
    parts = {
        'Bud': bud(style, c, 'b'),
        'CaseBack': case_back(style, c, 'k'),
        'CaseFront': case_front(style, c, 'f', with_led),
    }
    for name, svg in parts.items():
        with open(os.path.join(out_dir, f'TWS_5e_{name}.svg'), 'w', encoding='utf-8') as f:
            f.write(svg + '\n')
    return parts


def inner(svg, prefix):
    """The body of an SVG for nesting, with its ids made unique."""
    body = svg[svg.index('>') + 1:svg.rindex('</svg>')]
    return body.replace('id="', f'id="{prefix}').replace('url(#', f'url(#{prefix}')


def scene_svg(style, colour, in_case):
    c = COLOURS[colour]
    b, k, f = bud(style, c, 'b'), case_back(style, c, 'k'), case_front(style, c, 'f')

    def nested(svg, prefix, x, y, w, h, vb, extra=''):
        return (f'<svg x="{x}" y="{y}" width="{w}" height="{h}" viewBox="{vb}" overflow="visible">'
                f'<g {extra}>{inner(svg, prefix)}</g></svg>')

    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="280" height="120" viewBox="0 0 280 120">']
    if in_case:
        cx, scale = 140, 1.02
    else:
        cx, scale = 220, 0.9
    cw, ch = 120 * scale, 100 * scale
    cxl, cyt = cx - cw / 2, 104 - ch
    out.append(f'<ellipse cx="{cx}" cy="{103}" rx="{cw * 0.5}" ry="{cw * 0.08}" fill="#000" opacity="0.12"/>')
    out.append(nested(k, 'k1', cxl, cyt, cw, ch, '0 0 120 100'))
    if in_case:
        for slot, mirror in ((38, False), (82, True)):
            s = 0.5 * scale
            hx, hy = cxl + slot * scale, cyt + 29 * scale
            t = f'translate({hx} {hy}) scale({-s if mirror else s} {s}) translate(-30 -27)'
            out.append(f'<g transform="{t}">{inner(b, "bi" + str(slot))}</g>')
    out.append(nested(f, 'f1', cxl, cyt, cw, ch, '0 0 120 100'))
    if not in_case:
        for x, mirror, tilt in ((58, False, 9), (126, True, -9)):
            s = 0.98
            t = f'translate({x} {6 + 27 * s}) rotate({tilt}) scale({-s if mirror else s} {s}) translate(-30 -27)'
            out.append(f'<ellipse cx="{x}" cy="{104}" rx="22" ry="3.5" fill="#000" opacity="0.1"/>')
            out.append(f'<g transform="{t}">{inner(b, "bo" + str(x))}</g>')
    out.append('</svg>')
    return ''.join(out)


def render(svg, width, height):
    png = bytes(resvg_py.svg_to_bytes(svg_string=svg, width=width, height=height))
    return Image.open(io.BytesIO(png)).convert('RGBA')


def sheet(path):
    styles = [('glossy', 'A  写实亮面'), ('flat', 'B  简约扁平')]
    colours = [('white', '白'), ('black', '黑'), ('blue', '天蓝')]
    tile_w, tile_h = 560, 240
    label_h = 44
    pad = 24
    width = pad + len(colours) * (tile_w + pad)
    height = pad + len(styles) * (label_h + tile_h * 2 + pad)
    canvas = Image.new('RGBA', (width, height), '#FFFFFF')
    draw = ImageDraw.Draw(canvas)
    try:
        font = ImageFont.truetype('C:/Windows/Fonts/msyhbd.ttc', 26)
        small = ImageFont.truetype('C:/Windows/Fonts/msyh.ttc', 20)
    except OSError:
        font = small = ImageFont.load_default()
    y = pad
    for style, title in styles:
        draw.text((pad, y + 4), title, fill='#1C1C1E', font=font)
        for i, (colour, cname) in enumerate(colours):
            x = pad + i * (tile_w + pad)
            draw.text((x + tile_w - 60, y + 10), cname, fill='#6E6E73', font=small)
            for row, in_case in enumerate((False, True)):
                ty = y + label_h + row * tile_h
                draw.rounded_rectangle((x, ty + 4, x + tile_w, ty + tile_h - 4), 18, fill='#F5F5F7')
                img = render(scene_svg(style, colour, in_case), tile_w, tile_h - 8)
                canvas.alpha_composite(img, (x, ty + 4))
        y += label_h + tile_h * 2 + pad
    canvas.convert('RGB').save(path)


def install(resource_dir):
    """Writes the glossy sets into the application's resources, one folder per colour."""
    folders = {'white': 'White', 'black': 'Black', 'blue': 'SkyBlue'}
    for colour, folder in folders.items():
        write_set(os.path.join(resource_dir, folder), 'glossy', colour, with_led=False)
    # The picture shown in the READMEs: the buds out beside the open case.
    with open(os.path.join(resource_dir, 'TWS_5e.svg'), 'w', encoding='utf-8') as f:
        f.write(scene_svg('glossy', 'white', False) + '\n')


if __name__ == '__main__' and len(sys.argv) > 2 and sys.argv[1] == '--install':
    install(sys.argv[2])
    print('installed')
    sys.exit(0)

if __name__ == '__main__':
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for style in ('glossy', 'flat'):
        for colour in COLOURS:
            write_set(os.path.join(out, style, colour), style, colour)
    sheet(os.path.join(out, 'comparison.png'))
    print('ok')
