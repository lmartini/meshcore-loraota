"""Permanent HSM release workflow. Only push and publish write to GitHub."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap

if __package__:
    from . import firmware_release as fw
else:
    import firmware_release as fw

REPO = 'lmartini/meshcore-loraota'
SUBJECT = 'HSM v1 , untested.'
HEADER = Path('src/helpers/FirmwareVersions.h')
CHANGELOG = Path('CHANGELOG.txt')
GUIDE = 'HSMv1-User-Guide.pdf'
ROLES = ('HSM_REPEATER', 'HSM_COMPANION', 'LORAOTA')
FORMATS = ('v1.19.0-HSMv1-v', 'v1.19.0-hsm-v', 'v1.19.0-LoraOTA-v')
TAG_PREFIX = 'meshcore-v1.19-hsm-'
require = fw.require


def run(*args, **kwargs):
    subprocess.run(list(map(str, args)), check=True, **kwargs)


def output(*args):
    return subprocess.check_output(list(map(str, args)), text=True).rstrip('\n')


def git(*args):
    return output('git', *args)


def versions(header=HEADER):
    text = header.read_text()
    result = []
    for role in ROLES:
        matches = re.findall(r'^#define MC_' + role + r'_RELEASE "([0-9]+\.[0-9]+\.[0-9]+)"$', text, re.M)
        require(len(matches) == 1, f'Expected one {role} release in {header}')
        result.append(matches[0])
    return tuple(result)


def companion_tag(numbers):
    return TAG_PREFIX + 'companion-' + numbers[1]


def tag_for(numbers):
    # Infer a companion-only bump, then keep that choice across invocations
    # using the committed history. Explicit combined release tags still work.
    tag = os.environ.get('HSM_RELEASE_TAG')
    if tag is None:
        current = versions()
        same_receivers = numbers[0] == current[0] and numbers[2] == current[2]
        if same_receivers and (numbers[1] != current[1] or
                               (CHANGELOG.exists() and history()[2][0] == companion_tag(numbers))):
            return companion_tag(numbers)
        return TAG_PREFIX + numbers[0]
    if tag == companion_tag(numbers):
        return tag
    require(re.fullmatch(re.escape(TAG_PREFIX + numbers[0]) + r'(?:-[a-zA-Z0-9_]+)*', tag),
            'Use the derived tag or append a unique suffix, for example -r2.')
    return tag


def dirty():
    return git('status', '--porcelain', '-uall', '--ignore-submodules=none')


def clean():
    if dirty():
        run('git', 'status', '--short', '-uall')
        raise RuntimeError('Commit reviewed changes with sync before this step.')


def describe(nums):
    return f'HSM {nums[0]}, companion {nums[1]}, LoRaOTA {nums[2]}'


def history():
    text = CHANGELOG.read_text(encoding='utf-8')
    entries = list(re.finditer(r'^\[(meshcore-[\w.-]+)\]$', text, re.M))
    tags = [m[1] for m in entries]
    require(tags and tags[0].startswith(TAG_PREFIX), 'Missing HSM heading in CHANGELOG.txt.')
    require(len(tags) == len(set(tags)), 'Duplicate tag in CHANGELOG.txt.')
    start = entries[0].start()
    return text[:start], text[start:], tags


def check_history(tag, numbers):
    _, body, _ = history()
    require(body.startswith(f'[{tag}]\n{describe(numbers)}\n- '),
            f'CHANGELOG.txt does not start with {tag} and {describe(numbers)}. '
            'Check HSM_RELEASE_TAG and run version before building.')


def changes(tag, previous):
    # Release notes take precedence over commit subjects. Only use tracked text.
    notes = f'docs/releases/{tag}.md'
    if git('ls-tree', '--name-only', 'HEAD', '--', notes):
        prose = git('show', 'HEAD:' + notes)
        items = []
        for line in prose.splitlines():
            line = line.strip()
            if not line or line.startswith('#'):
                items.append('')
            elif line.startswith(('- ', '* ')):
                items.append(line[2:])
            elif items and items[-1]:
                items[-1] += ' ' + line
            else:
                items.append(line)
        items = [re.sub(r'\[([^]]+)\]\([^)]+\)', r'\1', s).replace('**', '').replace('`', '')
                 for s in items if s]
        if items:
            return items

    # A fresh checkout may lack tags (sync fetches main with --no-tags).
    ref = 'refs/tags/' + previous
    if git('tag', '--list', previous) and ancestor(ref, 'HEAD'):
        base = ref
    else:
        base = git('log', '-1', '--format=%H', '-S[' + previous + ']', '--', CHANGELOG)
        require(base, 'Cannot find the previous release. Add release notes in ' + notes)
    subjects = git('log', '--reverse', '--no-merges', '--format=%s', base + '..HEAD').splitlines()
    items = list(dict.fromkeys(s for s in subjects if s and s != SUBJECT))
    # The standard sync commit deliberately has a generic subject.
    if SUBJECT in subjects or not items:
        paths = git('diff', '--name-only', '-z', base, 'HEAD').split('\0')
        areas = sorted({'/'.join(p.split('/')[:2]) for p in paths if p and p != str(CHANGELOG)})
        if areas:
            items.append('Changed files and directories include ' + ', '.join(areas) + '.')
    return items or ['Version update only.']


def bump(numbers):
    clean()
    old = versions()
    require(all(re.fullmatch(r'(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)', n, re.ASCII)
                for n in numbers), 'Specify three x.y.z release numbers.')
    require(len(FORMATS[1] + numbers[1]) < 20, 'Companion version exceeds the device info field.')
    require(all(len(n) <= 10 for n in numbers), 'Release number is too long for small displays.')
    new_tag = tag_for(numbers)
    intro, body, tags = history()
    if old == numbers and new_tag == tags[0]:
        check_history(new_tag, numbers)
        print('Already set:', describe(numbers))
        return
    for a, b in zip(old, numbers):
        require(tuple(map(int, a.split('.'))) <= tuple(map(int, b.split('.'))), 'Refusing a version downgrade.')
    require(new_tag not in tags, f'{new_tag} already recorded. Set HSM_RELEASE_TAG with a fresh suffix.')
    require(not git('tag', '--list', new_tag), f'{new_tag} already exists. Use a new release tag.')
    bullets = [textwrap.fill(s, width=78, initial_indent='- ', subsequent_indent='  ',
                             break_long_words=False, break_on_hyphens=False)
               for s in changes(new_tag, tags[0])]
    entry = '\n'.join([f'[{new_tag}]', describe(numbers), *bullets])
    text = HEADER.read_text()
    for key, prev, new in zip(ROLES, old, numbers):
        prefix = f'#define MC_{key}_RELEASE '
        text = text.replace(prefix + f'"{prev}"', prefix + f'"{new}"')
    with tempfile.TemporaryDirectory(dir=HEADER.parent) as d:
        tmp = Path(d) / HEADER.name
        tmp.write_text(text)
        require(versions(tmp) == numbers, 'Version update failed')
        log = Path(d) / CHANGELOG.name
        log.write_text(intro + entry + '\n\n' + body, encoding='utf-8')
        log.chmod(CHANGELOG.stat().st_mode & 0o777)
        tmp.chmod(HEADER.stat().st_mode & 0o777)
        tmp.replace(HEADER)
        log.replace(CHANGELOG)
    check_history(new_tag, numbers)
    run('git', 'commit', '-m', SUBJECT, '-m', describe(numbers), '--', HEADER, CHANGELOG)
    print(entry)
    print('Release tag:', new_tag)


def fork():
    if 'personal' not in git('remote').splitlines():
        run('git', 'remote', 'add', 'personal', f'https://github.com/{REPO}.git')
    for flags in ([], ['--push']):
        url = git('remote', 'get-url', *flags, '--all', 'personal')
        require(re.fullmatch(r'(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)' +
                             re.escape(REPO) + r'(?:\.git)?', url),
                'Check git remote -v. personal must point only to ' + REPO)


def github():
    os.environ['GH_HOST'] = 'github.com'
    require(output('gh', 'api', 'user', '--jq', '.login') == REPO.split('/')[0],
            'Check the active gh account or GH_TOKEN.')
    require(output('gh', 'api', 'repos/' + REPO, '--jq', '.permissions.push') == 'true',
            'No push access to ' + REPO)


def network_git(*args):
    auth = ['-c', 'credential.https://github.com.helper=',
            '-c', 'credential.https://github.com.helper=!gh auth git-credential'] if shutil.which('gh') else []
    run('git', *auth, *args)


def fetch():
    fork()
    network_git('fetch', '--no-tags', 'personal', 'refs/heads/main:refs/remotes/personal/main')
    return git('rev-parse', 'personal/main')


def ancestor(a, b):
    return subprocess.run(['git', 'merge-base', '--is-ancestor', a, b]).returncode == 0


def sync():
    remote = fetch()
    if not ancestor(remote, 'HEAD'):
        require(ancestor('HEAD', remote), 'Histories diverged. Inspect git log --left-right HEAD...personal/main.')
        run('git', 'merge', '--ff-only', '--no-autostash', remote)
        print('Fast-forwarded. Rerun sync with the updated release tool.')
        return
    if not dirty():
        print('Clean checkout. Local commits ahead of personal/main:', git('rev-list', '--count', 'personal/main..HEAD'))
        return
    run('git', 'status', '--short', '-uall')
    require(not git('ls-files', '-u'), 'Resolve merge conflicts before sync.')
    # Preview the actual working files in a scratch index. A rejected review
    # must leave the original staging area, untracked files and edits alone.
    head = git('rev-parse', 'HEAD')
    index = git('write-tree')
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(d) / 'index'))
        run('git', 'read-tree', head, env=env)
        run('git', 'add', '-A', '--', '.', env=env)
        tree = subprocess.check_output(['git', 'write-tree'], env=env, text=True).strip()
        paths = git('diff', '--name-only', '-z', head, tree).split('\0')
        for path in filter(None, paths):
            name = Path(path).name.lower()
            require(name not in {'platformio.local.ini', '.env', 'credentials', 'id_rsa', 'id_ed25519', GUIDE.lower()}
                    and not name.startswith('.env.') and not name.endswith(('.pem','.key','.p12','.bin','.elf','.zip','.uf2','.hex'))
                    and not path.startswith(('.pio/', 'firmware/')),
                    'Keep local credentials, images and overrides outside the commit: ' + path)
        require(tree != git('rev-parse', 'HEAD^{tree}'), 'Working files match HEAD but the index differs. Review git diff --cached.')
        staged = set(git('diff', '--cached', '--name-only', '-z').split('\0')) - {''}
        changed = set(git('diff', '--name-only', '-z', index, tree).split('\0')) - {''}
        require(not staged.intersection(changed), 'Partially staged files: ' +
                ', '.join(sorted(staged.intersection(changed))) + '. Review and stage those complete files first.')
        run('git', 'diff', '--check', head, tree)
        run('git', 'diff', '--stat', head, tree)
        answer = input('Review shown files for secrets. Type diff for details or commit to commit them locally: ')
        if answer == 'diff':
            run('git', 'diff', head, tree)
            answer = input('Type commit to commit these files locally: ')
        require(answer == 'commit', 'No commit made.')
        require(head == git('rev-parse', 'HEAD') and index == git('write-tree'), 'Checkout changed while reviewing.')
        run('git', 'add', '-A', '--', '.', env=env)
        require(tree == subprocess.check_output(['git', 'write-tree'], env=env, text=True).strip(),
                'Files changed while reviewing. Review again.')
        run('git', 'read-tree', tree)
        run('git', 'commit', '-m', SUBJECT, '-m', describe(versions()))
    clean()


def guide():
    specified = os.environ.get('RELEASE_GUIDE')
    paths = [Path(specified)] if specified else [Path('..') / GUIDE, Path(GUIDE)]
    files = [p for p in paths if p.is_file() and not p.is_symlink()]
    require(files and len({fw.digest(p) for p in files}) == 1,
            'Set RELEASE_GUIDE to the current PDF. No guide found or two different copies exist.')
    return files[0].resolve()


def matrix(profile, nums):
    entries = {}
    for line in output('make', '-s', '--no-print-directory', 'release-list-combined', 'HSM_PROFILE=' + profile).splitlines():
        name, ext, stem, extra = line.split('|')
        role = 2 if '_hsm_' not in name else int('_companion' in name)
        require(stem.endswith(FORMATS[role] + nums[role]), 'Incorrect version for ' + name)
        require(name not in entries, 'Duplicate build ' + name)
        entries[name] = {stem + '.' + t for t in (ext, extra) if t}
    require(entries and any('_hsm_companion' in n for n in entries) and
            any('_hsm_repeater' in n for n in entries) and any('_hsm_' not in n for n in entries),
            'Incomplete Makefile release matrix.')
    return entries


def check(stage, tag, nums):
    clean()
    manifest = fw.verify(stage)
    require((manifest['commit'], manifest['tag'], manifest['repository']) ==
            (git('rev-parse', 'HEAD'), tag, REPO), 'Stage does not match this commit, tag and fork.')
    docs = [a for a in manifest['artifacts'] if a['file'] == GUIDE]
    require(len(docs) == 1 and docs[0].get('kind') == 'user-guide' and
            fw.digest(stage / GUIDE) == fw.digest(guide()), 'Guide missing or changed since build.')
    core = matrix('core', nums)
    assets = [a for a in manifest['artifacts'] if a['file'] != GUIDE]
    actual = {(a['environment'], a['file']) for a in assets}
    missing = set(manifest.get('unavailable_hsm', []))
    pairs = lambda spec: {(e, f) for e, files in spec.items() for f in files}
    require(len(assets) == len(actual), 'Duplicate firmware assets.')
    if tag == companion_tag(nums):
        expected = {(e, f) for e, f in pairs(core) if '_hsm_companion_' in e}
        require(actual == expected and not missing, 'Expected exactly the HSM companion images.')
    elif actual == pairs(core) and not missing:
        print('Core package only.')
    else:
        full = matrix('all', nums)
        require(pairs(core) <= actual <= pairs(full), 'Wrong assets or incomplete core.')
        require(all('_hsm_repeater' in n for n in missing) and missing <= (full.keys() - core.keys()) and
                actual == {(e, f) for e, f in pairs(full) if e not in missing}, 'Unreported or partial builds.')
    for env, name in actual:
        fw.check_receiver_version(env, Path(name).stem, stage / name)
        if name.endswith('.zip') and (env, name[:-4] + '.bin') in actual:
            require(fw.application_bytes(stage / name) == (stage / (name[:-4] + '.bin')).read_bytes(),
                    'DFU pair mismatch for ' + env)
    if missing:
        print('Unavailable extended targets:', ', '.join(sorted(missing)))
    print('Verified', len({e for e, _ in actual}), 'environments,', len(actual), 'firmware files and one guide.')
    print(stage)


def build(action, stage, tag, nums):
    clean()
    companion = action == 'build-companion'
    require(companion == (tag == companion_tag(nums)),
            'Use build-companion for a companion tag and build, build-core or build-available for combined tags.')
    require(not stage.exists(), f'Existing release directory {stage}. Keep it or move it aside first.')
    require(not Path('platformio.local.ini').exists(), 'Remove local PlatformIO overrides from this release checkout.')
    pdf = guide()
    pio = os.environ.get('PIO') or str(Path.home() / '.venvs/meshcore/bin/pio')
    if not os.access(pio, os.X_OK):
        pio = shutil.which(os.environ.get('PIO') or 'pio')
    require(pio, 'Set PIO to the PlatformIO executable.')
    os.environ.pop('PLATFORMIO_BUILD_DIR', None)
    for key in ('BUILD_CPUS', 'BUILD_WORKERS'):
        if os.environ.get(key):
            require(re.fullmatch('[1-9][0-9]*', os.environ[key]), key + ' must be a positive integer.')
    cpus = os.environ.get('BUILD_CPUS') or str(os.cpu_count() or 1)
    os.environ['BUILD_CPUS'] = cpus
    profile = 'core' if companion or action == 'build-core' else 'all'
    matrix(profile, nums)
    initial = git('rev-parse', 'HEAD')
    run(pio, '--version')
    run(sys.executable, 'tools/hsm_targets.py', '--pio', pio, '--check')
    run('make', 'check-loraota', 'PIO=' + pio)
    run('make', '-C', 'hsm/tests', '-j', cpus, 'check')
    for test in ('discovery', 'e290_console', 'boot_version'):
        run('sh', f'tests/{test}/run.sh')
    for test in ('test_release', 'test_hsm_release'):
        run(sys.executable, '-B', f'tests/firmware_release/{test}.py')
    clean()
    require(initial == git('rev-parse', 'HEAD'), 'Checkout changed during preflight.')
    stage.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=stage.parent, prefix='.' + tag + '.') as tmp:
        target = 'release-build-hsm-companion' if companion else 'release-build-combined'
        run('make', target, 'HSM_PROFILE=' + profile,
            'HSM_ALLOW_PARTIAL=' + str(int(action == 'build-available')),
            'RELEASE_TAG=' + tag, 'RELEASE_REPO=' + REPO, 'RELEASE_DIR=' + tmp,
            'RELEASE_GUIDE=' + str(pdf), 'PIO=' + pio)
        # A fresh companion build has no RAK library directory or repeater BIN.
        env = dict(os.environ)
        if companion:
            env.setdefault('BOARD_CRYPTO', str(Path(
                '.pio/libdeps/Heltec_E290_hsm_companion_ble_wifi_ota/Crypto').resolve()))
            env.pop('HSM_TEST_BIN', None)  # onboard.h generates a 1 MB image
        for test in ('board-check', 'file-check'):
            run('make', '-C', 'hsm/tests', test, env=env)
        if not companion:
            env['HSM_TEST_BIN'] = str(Path('.pio/build/Heltec_E290_hsm_repeater/firmware.bin').resolve())
        run('hsm/tests/board-test', env=dict(env, HSM_BENCH_HOPS='10'))
        require(initial == git('rev-parse', 'HEAD'), 'HEAD changed during build.')
        check(Path(tmp) / tag, tag, nums)
        require(not stage.exists(), 'Another build already staged this release.')
        (Path(tmp) / tag).rename(stage)
    print('Ready:', stage)


def push(tag, nums):
    head = git('rev-parse', 'HEAD')
    require(ancestor(fetch(), head), 'personal/main has moved. Sync and rebuild before pushing.')
    ref = 'refs/tags/' + tag
    if git('tag', '--list', tag):
        require(git('rev-parse', ref + '^{commit}') == head, 'Tag points elsewhere. Never move a published tag.')
    else:
        run('git', 'tag', '-a', tag, head, '-m', SUBJECT, '-m', describe(nums))
    # A conflicting remote tag rejects the entire atomic update.
    network_git('push', '--atomic', 'personal', head + ':refs/heads/main', ref + ':' + ref)
    print('Pushed', head, tag, 'to', REPO)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('status','sync','version','build','build-core',
                                         'build-available','build-companion','check','push','publish'))
    parser.add_argument('numbers', nargs='*', help='version only: HSM_REPEATER HSM_COMPANION LEGACY_OTA')
    args = parser.parse_args()
    require(len(args.numbers) == (3 if args.action == 'version' else 0),
            'Use version HSM_REPEATER HSM_COMPANION LEGACY_OTA, for example version 2.9.3 3.8.1 2.8.4.')
    require(Path(git('rev-parse', '--show-toplevel')).resolve() == Path.cwd(), 'Run in the checkout root.')
    nums = versions()
    if args.action == 'status':
        print(describe(nums), flush=True)
        run('git', 'status', '-sb', '-uall')
        run('git', 'remote', '-v')
        if git('branch', '-r', '--list', 'personal/main'):
            print('Cached personal/main relative to HEAD (behind, ahead):',
                  git('rev-list', '--left-right', '--count', 'personal/main...HEAD'))
        print('Release tag:', tag_for(nums))
        return
    require(git('branch', '--show-current') == 'main', 'Run on main in MeshCore-git.')
    if args.action == 'sync':
        sync()
        return
    if args.action == 'version':
        bump(tuple(args.numbers))
        return
    tag = tag_for(nums)
    check_history(tag, nums)
    stage = Path('../../firmware/releases').resolve() / tag
    if args.action.startswith('build'):
        build(args.action, stage, tag, nums)
        return
    check(stage, tag, nums)
    if args.action == 'check':
        return
    fork()
    github()
    if args.action == 'push':
        push(tag, nums)
    else:
        run(sys.executable, 'tools/firmware_release.py', 'publish', '--tag', tag,
            '--repo', REPO, '--directory', stage.parent, '--gh', 'gh')


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, ValueError, OSError, EOFError, KeyError, subprocess.CalledProcessError) as exc:
        sys.exit('Release stopped. ' + str(exc))
