#!/usr/bin/env python3
"""Gera src/web_assets.h a partir de src/web/."""
def arr(name, path, nul):
    d = open(path, 'rb').read()
    body = ''.join(','.join(str(b) for b in d[i:i+20]) + ',\n' for i in range(0, len(d), 20))
    return 'static const unsigned char %s[] = {\n%s%s};\nstatic const unsigned int %s_len = %d;\n' % (
        name, body, '0\n' if nul else '', name, len(d))
open('src/web_assets.h', 'w').write('/* Gerado por tools/embed.py - nao editar. */\n'
    + arr('web_index_html', 'src/web/index.html', True) + arr('web_logo_png', 'src/web/logo.png', False))
open('src/home_icon_png.h', 'w').write('/* Gerado por tools/embed.py - nao editar. */\n'
    + arr('home_icon_png', 'assets/icon0.png', False))
_x, _y, _w, _h = open('assets/logo_bc7.txt').read().split()
open('src/home_bg_data.h', 'w').write('/* Gerado por tools/embed.py - nao editar. */\n'
    + arr('home_bg_logo', 'assets/logo_bc7.bin', False)
    + '#define HOME_BG_LOGO_X %s\n#define HOME_BG_LOGO_Y %s\n#define HOME_BG_LOGO_W %s\n#define HOME_BG_LOGO_H %s\n' % (_x, _y, _w, _h))
