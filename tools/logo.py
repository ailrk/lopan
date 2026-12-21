#!/usr/bin/env python3
# tools/logo.py DIR: writes DIR/logo.svg, the logo of the site, its favicon and the app's icon.
# `just icon` runs it, then draws the window's bitmap from logo.svg.
#
# lopan's logo, flat: a black bagua octagon, fine white trigrams in the Early Heaven order (☰ at
# the top), a brass plate, and on it a sinan (司南), the lodestone spoon that was the first compass.
import math, sys

C = 32
FACE, WHITE, BRASS, GOLD, SHADE = '#151413', '#f2ede3', '#c99a4a', '#e7b95e', '#c48d38'
K = 1 / math.cos(math.pi / 8)          # circumradius of an octagon, per unit of apothem

def octa(apothem):
    R = apothem * K
    return ' '.join(f'{C+R*math.sin(math.radians(a+22.5)):.2f},{C-R*math.cos(math.radians(a+22.5)):.2f}'
                    for a in range(0, 360, 45))

# bits from the inner line (the bottom one) to the outer
TRI = [(0, '111'), (45, '011'), (90, '010'), (135, '001'), (180, '000'), (225, '100'), (270, '101'), (315, '110')]

def trigrams(r0, step, half, gap, width):
    out = []
    for ang, bits in TRI:
        d = ''
        for k, b in enumerate(bits):
            y = C - (r0 + k * step)
            d += (f'M{C-half:.2f} {y:.2f}H{C+half:.2f}' if b == '1' else
                  f'M{C-half:.2f} {y:.2f}H{C-gap:.2f}M{C+gap:.2f} {y:.2f}H{C+half:.2f}')
        out.append(f'<path transform="rotate({ang} {C} {C})" d="{d}"/>')
    return f'<g stroke="{WHITE}" stroke-width="{width}" fill="none">{"".join(out)}</g>'

# the spoon: an oval bowl at the origin and a long tapering handle with a round tip
SPOON = ('M-0.95 -21.6A0.95 0.95 0 0 1 0.95 -21.6L1.6 -9.6C1.8 -8.7 2.5 -8.0 3.6 -7.45'
         'A7.2 8.6 0 1 1 -3.6 -7.45C-2.5 -8.0 -1.8 -8.7 -1.6 -9.6Z')
BOWL_SHADE = 'M-5.2 1.5A5.6 6.6 0 0 0 5.2 1.5A6.4 5.2 0 0 1 -5.2 1.5Z'

def spoon(scale, shade=True):
    # tilted 45°, centred on the plate (translate(0 6.5) puts the middle of its length on the origin)
    s = f'<g transform="translate({C} {C}) rotate(45) scale({scale}) translate(0 6.5)"><path d="{SPOON}" fill="{GOLD}"/>'
    if shade: s += f'<path d="{BOWL_SHADE}" fill="{SHADE}"/>'
    return s + '</g>'

def full():
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64">
<polygon points="{octa(30)}" fill="{FACE}" stroke="{FACE}" stroke-width="2" stroke-linejoin="round"/>
{trigrams(18.2, 3.3, 5.0, 0.75, 1.7)}
<polygon points="{octa(15.6)}" fill="none" stroke="{BRASS}" stroke-width="1.1" stroke-linejoin="round"/>
{spoon(0.9)}
</svg>
'''

out = sys.argv[1] if len(sys.argv) > 1 else 'site'
open(f'{out}/logo.svg', 'w').write(full())
