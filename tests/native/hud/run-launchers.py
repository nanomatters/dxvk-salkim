#!/usr/bin/env python3
"""Check the HUD process filter with exact names, case variants and near matches."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
probe = r'''
#include "dxvk_hud_process.h"
int main() {
  return dxvk::hud::isProcessExcluded() ? 1 : 0;
}
'''

with tempfile.TemporaryDirectory(prefix='dxvk-hud-launchers-') as tmp:
    directory = Path(tmp)
    binary = directory / 'probe'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17',
                    '-Iinclude/native/windows', '-Isrc/dxvk/hud', '-Isrc/util',
                    'src/util/util_env.cpp', 'src/util/util_string.cpp',
                    '-x', 'c++', '-', '-o', str(binary)],
                   cwd=root, input=probe, text=True, check=True)
    excluded = ('sTeAm.ExE', 'SteamWebHelper.EXE', 'gameoverlayui64.exe',
                'EpicWebHelper.exe', 'Battle.net.exe', 'Amazon Games UI.exe',
                'GalaxyClient.exe', 'msedgewebview2.exe', 'rundll32.exe', 'Launcher')
    allowed = ('game.exe', 'steamwebhelper-game.exe', 'Launcher.exe', 'myGalaxyClient.exe')
    for name in (*excluded, *allowed):
        exe = directory / name
        exe.hardlink_to(binary)
        status = subprocess.run([exe]).returncode
        if status != int(name in excluded):
            raise RuntimeError(f'{name}: unexpected exit status {status}')
    print(f'HUD process filter: {len(excluded) + len(allowed)} names passed')
