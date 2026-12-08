"""Writes Online Mod/expected-files.txt: what a correct install of this release looks like (each game file the
online fingerprint covers, with its SHA-256; no game content). The game's CHECK GAME FILES compares a player's
files against it and names what is extra, missing or changed (src/online/filecheck.h).

Usage, at release time (after tools/package.py <version>):
  1. install the new zip into a CLEAN copy of the game (install.ps1 -Zip target/online/Online-Mod.zip -GameDir <copy> -NoPause)
  2. python tools/expected_files.py <copy> <version>
  3. python tools/package.py <version> again, so the zip has the list
The list is checked: its fingerprint must equal the one the installer recorded (Online Mod/installed-state.json).
Mirrors Online-Inventory -Runtime -Installed and Online-Fingerprint in Online Mod/Sync Online.ps1."""
import hashlib
import json
import os
import sys

game, version = sys.argv[1], sys.argv[2]
repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


files = []
for top in ('data', 'deathforth', 'gfx'):
    for folder, _, names in os.walk(os.path.join(game, top)):
        for n in names:
            rel = os.path.relpath(os.path.join(folder, n), game).replace('\\', '/')
            if rel != 'deathforth/mods/display.df':
                files.append(rel)
names = ['prog.exe', 'steam_api.dll', 'steam_wrapper.dll', 'SDL2.dll', 'SDL2_mixer.dll', 'smpeg2.dll']
names += [n for n in ('dr_rare_unlocks.dll', 'steam_appid.txt') if os.path.exists(os.path.join(game, n))]
for n in sorted(os.listdir(game)):
    p = os.path.join(game, n)
    if os.path.isfile(p) and n != 'drtc-game.exe' and os.path.splitext(n)[1].lower() in ('.dll', '.exe') \
            and n not in ('dr_online.dll', 'online-probe.exe') and n not in names:
        names.append(n)
names += ['dr_online.dll', 'online-probe.exe', 'online-content.dat']
files += names
files.sort()  # ordinal (code points), like .NET's StringComparer.Ordinal for these names
hashes = [(f, sha(os.path.join(game, 'drtc-game.exe' if f == 'prog.exe' else f))) for f in files]
fingerprint = hashlib.sha256('\n'.join(f'{k}={v}' for k, v in hashes).encode('utf-8')).hexdigest()
recorded = json.load(open(os.path.join(game, 'Online Mod', 'installed-state.json'), encoding='utf-8-sig'))['fingerprint']
if fingerprint != recorded:
    sys.exit(f'fingerprint {fingerprint[:8]} differs from the installer\'s {recorded[:8]}: the file list is wrong')
manifest = json.load(open(os.path.join(repo, 'Online Mod', 'overlay-manifest.json'), encoding='utf-8'))
out = os.path.join(repo, 'Online Mod', 'expected-files.txt')
with open(out, 'w', encoding='utf-8', newline='\n') as f:
    f.write(f'#version={version}\n#build={manifest.get("steam_build", "")}\n#fingerprint={fingerprint}\n')
    for k, v in hashes:
        f.write(f'{k}={v}\n')
print(len(hashes), 'files, fingerprint', fingerprint[:8], '->', out)
