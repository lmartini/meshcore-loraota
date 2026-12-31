#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the Makefile's firmware selection and publish verified release assets."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

# Imports must not create untracked files during clean release builds.
if __name__ == '__main__':
    sys.dont_write_bytecode = True

if __package__:
    from .check_loraota import check_image, expected_board
else:
    from check_loraota import check_image, expected_board


def run(*args, capture=False):
    return subprocess.run(list(map(str, args)), check=True, text=True,
                          stdout=subprocess.PIPE if capture else None).stdout


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def clean_commit():
    require(not run('git', 'status', '--porcelain', '--untracked-files=all',
                    '--ignore-submodules=none', capture=True).strip(),
            'Commit/stash source changes and untracked files before release-build.')
    return run('git', 'rev-parse', 'HEAD', capture=True).strip()


def check_tag(tag):
    require(bool(re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]*', tag)) and '..' not in tag,
            'Set RELEASE_TAG to a version name (letters, digits, dot, underscore, hyphen).')
    run('git', 'check-ref-format', 'refs/tags/' + tag)


def application_bytes(image):
    if image.suffix != '.zip':
        return image.read_bytes()
    with zipfile.ZipFile(image) as archive:
        require(archive.namelist().count('firmware.bin') == 1,
                f'{image.name} must contain exactly one firmware.bin')
        return archive.read('firmware.bin')


def check_receiver_version(env, stem, image):
    if '_hsm_' in env:
        version = re.search(r'(v[0-9.]+-(?:HSMv1|hsm)-v[0-9.]+)$', stem)
        require(version, f'{env}: missing HSM version in {stem}')
        require(version[1].encode('ascii') + b'\x00' in application_bytes(image),
                f'{env}: {image.name} does not contain expected firmware version {version[1]}')
        return
    # COMPANION_VERSION is independent. Receiver filenames carry the embedded
    # version, except that RAK4631 Sensor IO keeps its own product identifier.
    if not re.search(r'_(?:repeater|sensor)(?:_|$)', env, re.I):
        return
    version = re.search(r'(v[0-9.]+-LoraOTA-v[0-9.]+)$', stem)
    if not version:
        return  # Allow separately named development builds.
    expected = version[1]
    if env == 'RAK_4631_sensor':
        expected = expected.replace('-LoraOTA-', '-RAK4631-Sensor-IO-')
    require(expected.encode('ascii') + b'\x00' in application_bytes(image),
            f'{env}: {image.name} does not contain expected firmware version {expected}')


def build(args, destination):
    require((Path.cwd() / 'platformio.ini').is_file(), 'Run from the MeshCore project root.')
    require(not destination.exists(), f'{destination} already exists; choose a new release tag.')
    commit = clean_commit()
    specs = []
    filenames = set()
    environments = set()
    for item in args.item:
        env, ext, stem, extract = item.split('|')
        require(bool(re.fullmatch(r'[A-Za-z0-9_-]+', env)), 'Invalid environment name.')
        require(ext in ('bin', 'zip') and extract in ('', 'bin') and
                (not extract or ext == 'zip'), 'Invalid artifact specification.')
        require(bool(re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]*', stem)), 'Invalid image filename.')
        expected_board(env)  # Reject a plain environment before starting a long build.
        require(env not in environments, 'Duplicate environment.')
        environments.add(env)
        names = [stem + '.' + ext] + ([stem + '.bin'] if extract else [])
        require(not filenames.intersection(names), 'Duplicate release filename.')
        filenames.update(names)
        specs.append((env, ext, stem, extract))
    require(bool(specs), 'No environments selected.')
    optional = set(getattr(args, 'optional_hsm', []))
    require(optional <= environments and all('_hsm_repeater' in e for e in optional)
            and optional != environments, 'Invalid optional environment list.')
    unavailable = []
    destination.parent.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix='.release-building-', dir=destination.parent))
    try:
        artifacts = []
        pio_version = run(args.pio, '--version', capture=True).strip()
        for env, ext, stem, extract in specs:
            # Clean each selected environment so old firmware cannot be packaged
            # after a failed/skipped build. Do not scan INSTALL_DIR for binaries.
            source = Path('.pio/build') / env / ('firmware.' + ext)
            try:
                run(args.pio, 'run', '-e', env, '-t', 'clean')
                require(not source.exists(), f'Clean left {source}; refusing stale firmware.')
                run(args.pio, 'run', '-e', env)
            except subprocess.CalledProcessError as error:
                if env not in optional or error.returncode <= 0:
                    raise
                unavailable.append(env)
                print(f'WARNING: failed to build {env}, excluded from release.', file=sys.stderr)
                continue
            require(source.is_file() and source.stat().st_size > 0, f'Missing/empty {source}')
            # Verify the actual application before packaging. A version label
            # alone can also appear in firmware that has no receiver.
            check_image(env, source)
            target = stage / (stem + '.' + ext)
            shutil.copyfile(source, target)
            outputs = [target]
            if extract:
                with zipfile.ZipFile(source) as archive:
                    entries = [i for i in archive.infolist() if i.filename == 'firmware.bin']
                    require(len(entries) == 1 and entries[0].file_size > 0,
                            f'{source} must contain exactly one nonempty firmware.bin')
                    target = stage / (stem + '.bin')
                    with archive.open(entries[0]) as src, target.open('wb') as dst:
                        shutil.copyfileobj(src, dst)
                    outputs.append(target)
            for target in outputs:
                if target.suffix == '.bin' or ('_hsm_' in env and not extract):
                    check_receiver_version(env, stem, target)
                artifacts.append({'environment': env, 'file': target.name,
                                  'bytes': target.stat().st_size, 'sha256': digest(target)})
        require(clean_commit() == commit, 'Source changed during release build; discard this build.')
        guide = getattr(args, 'guide', None)
        if guide:
            source = Path(guide)
            require(source.is_file() and not source.is_symlink(), 'Missing or unsafe user guide')
            pdf = stage / 'HSMv1-User-Guide.pdf'
            require(not pdf.exists(), 'Duplicate guide')
            shutil.copyfile(source, pdf)
            data = pdf.read_bytes()
            require(data.startswith(b'%PDF-') and b'%%EOF' in data[-2048:] and
                    digest(source) == digest(pdf), 'Invalid, incomplete or changed user guide')
            artifacts.append(dict(environment='documentation', kind='user-guide',
                                  file=pdf.name, bytes=len(data), sha256=digest(pdf)))
        manifest = {'schema': 1, 'tag': args.tag, 'repository': args.repo,
                    'commit': commit, 'built_utc': datetime.now(timezone.utc).isoformat(),
                    'platformio': pio_version, 'artifacts': artifacts}
        if unavailable:
            manifest['unavailable_hsm'] = unavailable
        (stage / 'build-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        notes = [f'# {args.tag}', '', f'Source commit: `{commit}`',
                 f'PlatformIO: {pio_version}', '',
                 'Built locally from the committed source. Successful compilation does not imply hardware validation.', '',
                 'Application images only; no bootloader is included.',
                 'ESP32 BINs are application-slot images, not merged first-install images.',
                 'nRF52 ZIPs are application DFU packages. Extracted BINs are for paired LoRa OTA receivers.',
                 'Install the matching bootloader/partition layout before an OTA update.', '',
                 '| Environment | Asset |', '| --- | --- |']
        notes += [f"| `{a['environment']}` | `{a['file']}` |" for a in artifacts]
        notes += ['', 'Verify downloaded assets with `sha256sum -c SHA256SUMS.txt`.',
                  'See the tagged source documentation for installation and recovery.']
        if guide:
            url = f'https://github.com/{args.repo}/releases/download/{args.tag}/{pdf.name}'
            notes[2:2] = [f'[HSMv1 user guide (PDF)]({url})', '']
        if unavailable:
            notes += ['', '## Excluded configurations', '',
                      'These extended HSM builds failed. No images are supplied for them.', '']
            notes += [f'- `{env}`' for env in unavailable]
        change_notes = Path('docs/releases') / (args.tag + '.md')
        if change_notes.is_file():
            # Release prose must belong to the source commit, just like code.
            committed_notes = run('git', 'show', f'{commit}:{change_notes.as_posix()}', capture=True)
            notes += ['', committed_notes.rstrip()]
        (stage / 'RELEASE_NOTES.md').write_text('\n'.join(notes) + '\n')
        files = sorted(stage.iterdir())
        (stage / 'SHA256SUMS.txt').write_text(''.join(f'{digest(p)}  {p.name}\n' for p in files))
        stage.rename(destination)
        print(f'Ready: {destination} ({len(artifacts)} assets). Nothing uploaded.')
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)
        raise


def verify(directory):
    checks = {}
    for line in (directory / 'SHA256SUMS.txt').read_text().splitlines():
        checksum, name = line.split('  ', 1)
        require(re.fullmatch(r'[0-9a-f]{64}', checksum) and
                re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]*', name) and
                name not in checks and name != 'SHA256SUMS.txt', 'Invalid checksum index.')
        checks[name] = checksum
    require({'build-manifest.json', 'RELEASE_NOTES.md'} <= checks.keys(), 'Missing metadata.')
    require({p.name for p in directory.iterdir()} == set(checks) | {'SHA256SUMS.txt'},
            'Unexpected or missing files in release directory.')
    for name, expected in checks.items():
        p = directory / name
        require(p.is_file() and not p.is_symlink() and digest(p) == expected,
                f'Checksum mismatch: {name}')
    manifest = json.loads((directory / 'build-manifest.json').read_text())
    require(manifest['schema'] == 1 and re.fullmatch(r'[0-9a-f]{40,64}', manifest['commit']),
            'Invalid release manifest.')
    require(set(checks) == {'build-manifest.json', 'RELEASE_NOTES.md'} |
            {a['file'] for a in manifest['artifacts']}, 'Manifest asset list mismatch.')
    for a in manifest['artifacts']:
        require(checks[a['file']] == a['sha256'] and
                (directory / a['file']).stat().st_size == a['bytes'], 'Manifest checksum/size mismatch.')
        if a['file'].endswith(('.bin', '.zip')):
            check_image(a['environment'], directory / a['file'])
    return manifest


def publish(args, directory):
    manifest = verify(directory)
    require(manifest['tag'] == args.tag and manifest['repository'] == args.repo,
            'Tag/repository does not match the staged release.')
    visibility = run(args.gh, 'repo', 'view', args.repo, '--json', 'visibility',
                     '--jq', '.visibility', capture=True).strip()
    require(visibility == 'PUBLIC', 'Repository must be public for public firmware downloads.')
    def remote_commit():
        ref = json.loads(run(args.gh, 'api', f'repos/{args.repo}/git/ref/tags/{args.tag}', capture=True))['object']
        for _ in range(8):
            if ref['type'] == 'commit':
                return ref['sha']
            require(ref['type'] == 'tag', 'Release ref does not resolve to a commit.')
            ref = json.loads(run(args.gh, 'api', f'repos/{args.repo}/git/tags/{ref["sha"]}', capture=True))['object']
        raise RuntimeError('Excessively nested release tag.')
    require(remote_commit() == manifest['commit'],
            'Push the release tag pointing to the built commit before publishing.')
    # Existing releases are never overwritten. A network failure may leave a
    # draft; the error preserves it for review instead of replacing any assets.
    run(args.gh, 'release', 'create', args.tag, '--repo', args.repo, '--verify-tag',
        '--draft', '--title', args.tag, '--notes-file', directory / 'RELEASE_NOTES.md')
    assets = sorted(directory.iterdir())
    try:
        run(args.gh, 'release', 'upload', args.tag, '--repo', args.repo, *assets)
        with tempfile.TemporaryDirectory(prefix='meshcore-release-verify-') as tmp:
            run(args.gh, 'release', 'download', args.tag, '--repo', args.repo, '--dir', tmp)
            fetched = Path(tmp)
            verify(fetched)
            require({p.name: digest(p) for p in fetched.iterdir()} ==
                    {p.name: digest(p) for p in assets}, 'Uploaded assets differ from local assets.')
        require(remote_commit() == manifest['commit'], 'Remote tag changed during upload.')
        run(args.gh, 'release', 'edit', args.tag, '--repo', args.repo, '--draft=false')
        run(args.gh, 'release', 'view', args.tag, '--repo', args.repo, '--json', 'url', '--jq', '.url')
    except BaseException:
        print('Publication incomplete. Inspect the GitHub release; uploaded assets were not overwritten. '
              'A failed upload/verification leaves a draft. Do not blindly republish.', file=sys.stderr)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['build', 'publish'])
    parser.add_argument('--tag', required=True)
    parser.add_argument('--repo', required=True)
    parser.add_argument('--directory', required=True)
    parser.add_argument('--pio', default='pio')
    parser.add_argument('--gh', default='gh')
    parser.add_argument('--guide', help='Stage one HSMv1 user guide PDF')
    parser.add_argument('--optional-hsm', action='append', default=[])
    parser.add_argument('--item', action='append', default=[])
    args = parser.parse_args()
    check_tag(args.tag)
    require(bool(re.fullmatch(r'[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+', args.repo)), 'Invalid repository.')
    destination = Path(args.directory).expanduser().resolve() / args.tag
    if args.action == 'build':
        root = Path(run('git', 'rev-parse', '--show-toplevel', capture=True).strip()).resolve()
        require(Path.cwd().resolve() == root, 'Run from the repository root.')
        require(root not in destination.parents, 'RELEASE_DIR must be outside the source tree.')
        build(args, destination)
    else:
        publish(args, destination)


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, ValueError, KeyError, OSError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        sys.exit(1)
