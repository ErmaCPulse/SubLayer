#!/usr/bin/env python3
"""Gera assets/logo_bc7.bin: o rectangulo do logotipo do fundo 4K, ja em
blocos BC7. Precisa de Pillow e numpy; so e preciso correr se mudar o
desenho. O gradiente e o QR sao gerados na consola (src/home_bg.c)."""
import numpy as np
from PIL import Image
W, H, CX, TOP_Y, LOGO_H = 3840, 2160, 2780, 588, 704
TOP, BOT = (20, 41, 74), (6, 11, 22)
logo = Image.open('assets/logo_hd.png').convert('RGBA')
logo = logo.resize((round(logo.width * LOGO_H / logo.height), LOGO_H), Image.LANCZOS)
x0 = (CX - logo.width // 2) // 4 * 4
x1 = (x0 + logo.width + 7) // 4 * 4
y0, y1 = TOP_Y, TOP_Y + LOGO_H
img = Image.new('RGB', (x1 - x0, y1 - y0))
for y in range(y0, y1):
    img.paste(tuple(a - (a - b) * y // (H - 1) for a, b in zip(TOP, BOT)),
              (0, y - y0, x1 - x0, y - y0 + 1))
img.paste(logo, (CX - logo.width // 2 - x0, 0), logo)
a = np.asarray(img, dtype=np.float64)
WEIGHTS = np.array([0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64])

def block(px):
    mean = px.mean(0); d = px - mean
    axis = np.linalg.eigh(d.T @ d)[1][:, -1]
    t = d @ axis
    e0, e1 = mean + axis * t.min(), mean + axis * t.max()
    def quant(e):  # valor = 2*q+1 (p-bit 1, para o alfa dar 255)
        return np.clip(np.round((e - 1) / 2), 0, 127).astype(int)
    def pick(q0, q1):
        pal = ((64 - WEIGHTS)[:, None] * (2*q0+1) + WEIGHTS[:, None] * (2*q1+1) + 32) >> 6
        return ((px[:, None, :] - pal[None]) ** 2).sum(2).argmin(1)
    q0, q1 = quant(e0), quant(e1)
    idx = pick(q0, q1)
    for _ in range(2):  # minimos quadrados sobre os extremos
        w = WEIGHTS[idx] / 64
        A = np.stack([1 - w, w], 1)
        if np.linalg.matrix_rank(A) < 2: break
        sol = np.linalg.lstsq(A, px, rcond=None)[0]
        q0, q1 = quant(sol[0]), quant(sol[1])
        idx = pick(q0, q1)
    if idx[0] > 7:
        q0, q1, idx = q1, q0, 15 - idx
    v, n = 1 << 6, 7
    for c in range(3):
        v |= int(q0[c]) << n | int(q1[c]) << (n + 7); n += 14
    v |= 127 << n | 127 << (n + 7); n += 14
    v |= 3 << n; n += 2
    for i, k in enumerate(idx):
        v |= int(k) << n; n += 3 if i == 0 else 4
    assert n == 128
    return v.to_bytes(16, 'little')

out = bytearray()
for by in range(0, y1 - y0, 4):
    for bx in range(0, x1 - x0, 4):
        out += block(a[by:by+4, bx:bx+4].reshape(16, 3))
open('assets/logo_bc7.bin', 'wb').write(out)
print('X', x0, 'Y', y0, 'W', x1 - x0, 'H', y1 - y0, len(out))
open('assets/logo_bc7.txt', 'w').write('%d %d %d %d\n' % (x0, y0, x1 - x0, y1 - y0))
