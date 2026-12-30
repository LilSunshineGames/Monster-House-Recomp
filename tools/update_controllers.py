#!/usr/bin/env python3
"""tools/update_controllers.py [gamecontrollerdb.txt] : makes src/controllers.cpp out of the
community's list of game controllers (https://github.com/mdqinc/SDL_GameControllerDB), fetched
unless given: its lines for Windows and for Linux, as they are."""
import os
import sys
import urllib.request

URL = 'https://raw.githubusercontent.com/mdqinc/SDL_GameControllerDB/master/gamecontrollerdb.txt'
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'src', 'controllers.cpp')
text = open(sys.argv[1], encoding='utf-8').read() if len(sys.argv) > 1 else urllib.request.urlopen(URL).read().decode('utf-8')


def lines(platform):
    out = []
    for line in text.splitlines():
        # What SDL knows by a name instead of an id, it knows well enough itself.
        if line[:1] in '0123456789abcdef' and line.endswith('platform:%s,' % platform) and line.isascii():
            out.append('"%s\\n"\n' % line.replace('\\', '\\\\').replace('"', '\\"'))
    return ''.join(out)


with open(OUT, 'w', encoding='ascii', newline='\n') as f:
    f.write('''// Which button is which on controllers that SDL does not know by itself. Made by
// tools/update_controllers.py from https://github.com/mdqinc/SDL_GameControllerDB
// (Copyright (C) 1997-2025 Sam Lantinga; its license is in THIRD_PARTY.md), only the lines for
// Windows and Linux; not to be edited by hand.
#include "menu_game.h"

static const char kControllers[] =
#ifdef _WIN32
''' + lines('Windows') + '#else\n' + lines('Linux') + '''#endif
;
static const bool g_set = (g_controller_db = kControllers, true);
''')
