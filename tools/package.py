"""Packages the merged mod: target/online/Online-Mod.zip (an "Online Mod" folder with the freshly built
dr_online.dll from build.py, the manifest's hashes and version updated). Prints the version and the zip's SHA-256.
Usage: python package.py <version, e.g. 0.4.29+drt.2> [output zip]"""
import hashlib
import json
import os
import shutil
import sys
import zipfile

here = os.path.dirname(os.path.abspath(__file__))
repo = os.path.dirname(here)
version = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(repo, 'target', 'online', 'Online-Mod.zip')
src = os.path.join(repo, 'Online Mod')
stage = os.path.join(repo, 'target', 'online', 'stage')
shutil.rmtree(stage, ignore_errors=True)
shutil.copytree(src, os.path.join(stage, 'Online Mod'), ignore=shutil.ignore_patterns('GameCache*', 'Profile', 'install-backups', '*.log', 'game-files-check.txt'))
mod = os.path.join(stage, 'Online Mod')
# the DR2C-Online license and its required credit line ship with every release
shutil.copy(os.path.join(repo, 'LICENSE-DR2C-Online.md'), mod)
# build.py builds dr_online.dll (and the rest) straight into Online Mod/overlay
manifest_path = os.path.join(mod, 'overlay-manifest.json')
manifest = json.load(open(manifest_path, encoding='utf-8'))
manifest['version'] = version
for name in manifest['files']:  # every overlay file's hash (scripts change too)
    path = os.path.join(mod, 'overlay', name)
    if os.path.exists(path):
        manifest['files'][name] = hashlib.sha256(open(path, 'rb').read()).hexdigest()
open(manifest_path, 'w', encoding='utf-8').write(json.dumps(manifest, indent=2) + '\n')
# the repo's copy shows the same version (the bench and test copies read it)
repo_manifest_path = os.path.join(src, 'overlay-manifest.json')
repo_manifest = json.load(open(repo_manifest_path, encoding='utf-8'))
if repo_manifest.get('version') != version:
    repo_manifest['version'] = version
    open(repo_manifest_path, 'w', encoding='utf-8', newline='').write(json.dumps(repo_manifest, indent=2) + '\n')
os.makedirs(os.path.dirname(out), exist_ok=True)
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for folder, _, files in os.walk(mod):
        for f in files:
            path = os.path.join(folder, f)
            z.write(path, os.path.relpath(path, stage))
print(version, hashlib.sha256(open(out, 'rb').read()).hexdigest(), out)
# CHECK GAME FILES needs Online Mod/expected-files.txt made from a clean install of THIS zip (tools/expected_files.py)
expected = {}
try:
    for line in open(os.path.join(src, 'expected-files.txt'), encoding='utf-8'):
        if '=' in line:
            k, v = line.rstrip().rsplit('=', 1)
            expected[k] = v
except OSError:
    pass
dll = hashlib.sha256(open(os.path.join(src, 'overlay', 'dr_online.dll'), 'rb').read()).hexdigest()
if expected.get('#version') != version or expected.get('dr_online.dll') != dll:
    print('NOT READY TO RELEASE: Online Mod/expected-files.txt is missing or not from this build. Install this zip into a'
          ' clean game copy, run tools/expected_files.py <copy> ' + version + ', then run package.py again.')

