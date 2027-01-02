"""Exercise version changes, remote sync and publication gates without GitHub."""
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools import hsm_release as h


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        env = patch.dict(os.environ, {'GIT_CONFIG_NOSYSTEM':'1','GIT_CONFIG_GLOBAL':os.devnull})
        env.start()
        self.addCleanup(env.stop)
        for k in ('GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE', 'RELEASE_GUIDE', 'HSM_RELEASE_TAG'):
            os.environ.pop(k, None)
        os.chdir(tmp.name)
        h.run('git', 'init', '-qb', 'main')
        h.run('git', 'config', 'user.email', 'test@example.invalid')
        h.run('git', 'config', 'user.name', 'test')
        h.HEADER.parent.mkdir(parents=True)
        shutil.copy(ROOT / h.HEADER, h.HEADER)
        self.tag = h.tag_for(h.versions())
        h.CHANGELOG.write_text(f'History\n\n[{self.tag}]\n{h.describe(h.versions())}\n- Previous release.\n')
        h.run('git', 'add', '.')
        h.run('git', 'commit', '-qm', 'base')
        self.base = h.git('rev-parse', 'HEAD')

    def test_mixed_staging_and_untracked(self):
        Path('a').write_text('first\n')
        h.run('git','add','a')
        Path('b').write_text('second\n')
        before = h.git('write-tree')
        with patch.object(h,'fetch',return_value=self.base):
            with patch('builtins.input',return_value='no'), self.assertRaises(RuntimeError):
                h.sync()
            self.assertEqual(before, h.git('write-tree'))
            with patch('builtins.input',return_value='commit'):
                h.sync()
            self.assertFalse(h.dirty())
            self.assertEqual(h.git('log','-1','--format=%s'),h.SUBJECT)
            self.assertEqual(h.git('show','HEAD:b'),'second')

    def test_overlap_and_secrets(self):
        Path('a').write_text('first\n')
        h.run('git','add','a')
        Path('a').write_text('different\n')
        with patch.object(h,'fetch',return_value=self.base):
            with self.assertRaisesRegex(RuntimeError,'Partially staged'):
                h.sync()
            Path('.env').write_text('test\n')
            with self.assertRaisesRegex(RuntimeError,'credentials'):
                h.sync()
        self.assertEqual(h.git('show',':a'),'first')

    def test_sync_fast_forward_and_divergence(self):
        Path('file').write_text('new\n')
        h.run('git','add','file')
        h.run('git','commit','-qm','new')
        remote = h.git('rev-parse','HEAD')
        h.run('git','switch','-qc','test',self.base)
        with patch.object(h,'fetch',return_value=remote):
            h.sync()
            self.assertEqual(h.git('rev-parse','HEAD'),remote)
            h.run('git','switch','-qc','other',self.base)
            h.run('git','commit','--allow-empty','-qm','diverged')
            with self.assertRaisesRegex(RuntimeError,'diverged'):
                h.sync()

    def test_version(self):
        a,b,c = h.versions()
        h.bump((a,b,c))
        self.assertEqual(self.base,h.git('rev-parse','HEAD'))
        x,y,z = a.split('.')
        updated = (f'{x}.{y}.{int(z)+1}',b,c)
        h.bump(updated)
        self.assertEqual(h.versions(),updated)
        self.assertFalse(h.dirty())
        with self.assertRaisesRegex(RuntimeError,'downgrade'):
            h.bump((a,b,c))
        with self.assertRaisesRegex(RuntimeError,'device info'):
            h.bump((updated[0],'1234567.2.3',c))

    def test_notes_and_repeat(self):
        a, b, c = h.versions()
        x, y, z = a.split('.')
        nums = (f'{x}.{y}.{int(z)+1}', b, c)
        tag = h.tag_for(nums)
        previous = h.history()[1]
        path = Path('docs/releases') / (tag + '.md')
        path.parent.mkdir(parents=True)
        path.write_text('## Changes\n\n- Fix **display** wrapping\n  on E290.\n- See [guide](guide.md).\n')
        h.run('git', 'add', path)
        h.run('git', 'commit', '-qm', 'Draft text')
        h.bump(nums)
        intro, body, tags = h.history()
        self.assertEqual(intro, 'History\n\n')
        self.assertEqual(tags, [tag, self.tag])
        self.assertTrue(body.endswith('- Fix display wrapping on E290.\n- See guide.\n\n' + previous))
        self.assertNotIn('Draft text', body)
        self.assertEqual(set(h.git('diff','--name-only','HEAD^','HEAD').splitlines()),
                         {str(h.HEADER), str(h.CHANGELOG)})
        head = h.git('rev-parse', 'HEAD')
        h.bump(nums)
        self.assertEqual(h.git('rev-parse', 'HEAD'), head)
        self.assertFalse(h.dirty())

    def test_no_tags_and_generic_sync(self):
        h.run('git', 'commit', '--allow-empty', '-qm', 'Fix the counter')
        Path('src/helpers/radio.cpp').write_text('example\n')
        h.run('git', 'add', '.')
        h.run('git', 'commit', '-qm', h.SUBJECT)
        os.environ['HSM_RELEASE_TAG'] = self.tag + '-r2'
        h.bump(h.versions())
        body = h.history()[1]
        self.assertIn('- Fix the counter', body)
        self.assertIn('src/helpers', body)
        self.assertNotIn(h.SUBJECT, body)
        self.assertNotIn('- base', body)
        self.assertFalse(h.dirty())
        with self.assertRaisesRegex(RuntimeError, 'CHANGELOG'):
            h.check_history(self.tag, h.versions())

    def test_companion_only_and_tag_boundary(self):
        a, b, c = h.versions()
        x, y, z = b.split('.')
        nums = (a, f'{x}.{y}.{int(z)+1}', c)
        tag = h.companion_tag(nums)
        self.assertEqual(h.tag_for(nums), tag)
        self.assertFalse(h.dirty())
        h.run('git', 'commit', '--allow-empty', '-qm', 'Already released')
        h.run('git', 'tag', '-a', self.tag, '-m', 'previous')
        h.run('git', 'commit', '--allow-empty', '-qm', 'Improve discovery')
        h.bump(nums)
        h.check_history(tag, nums)
        self.assertEqual(h.tag_for(h.versions()), tag)
        head = h.git('rev-parse', 'HEAD')
        h.bump(nums)
        self.assertEqual(h.git('rev-parse', 'HEAD'), head)
        with self.assertRaisesRegex(RuntimeError, 'build-companion'):
            h.build('build', Path('stage'), tag, nums)
        self.assertNotIn('Already released', h.history()[1])
        self.assertIn('- Improve discovery', h.history()[1])

    def test_companion_matrix(self):
        # Check the real Makefile independently of the temporary git checkout.
        nums = h.versions()
        with patch.object(h, 'output', side_effect=lambda *cmd:
                          subprocess.check_output(cmd, cwd=ROOT, text=True)):
            core = h.matrix('core', nums)
            args = shlex.split(h.output('make', '-n', 'release-build-hsm-companion'))
        items = [args[i+1].split('|') for i, a in enumerate(args) if a == '--item']
        expected = {e: files for e, files in core.items() if '_hsm_companion_' in e}
        self.assertEqual(len(items), len(expected))
        self.assertEqual({e: {stem + '.' + ext} for e, ext, stem, extra in items if not extra}, expected)
        tag = h.companion_tag(nums)
        Path(h.GUIDE).write_bytes(b'guide')
        docs = dict(file=h.GUIDE, kind='user-guide')
        images = [dict(environment=e, file=f) for e in expected for f in expected[e]]
        other = next(dict(environment=e, file=f) for e in core if e not in expected for f in core[e])
        manifest = dict(commit=self.base, tag=tag, repository=h.REPO, artifacts=[docs] + images)
        with patch.object(h, 'clean'), patch.object(h.fw, 'verify', return_value=manifest), \
                patch.object(h.fw, 'check_receiver_version') as version, patch.object(h, 'matrix', return_value=core):
            h.check(Path('.'), tag, nums)
            self.assertEqual(version.call_count, len(images))
            for bad in (images[:-1], images + [other], images + images[:1]):
                manifest['artifacts'] = [docs] + bad
                with self.assertRaises(RuntimeError):
                    h.check(Path('.'), tag, nums)

    def test_history_validation(self):
        h.CHANGELOG.write_text(h.CHANGELOG.read_text() * 2)
        with self.assertRaisesRegex(RuntimeError, 'Duplicate'):
            h.check_history(self.tag, h.versions())

    def test_fork_and_guide(self):
        h.run('git','remote','add','personal','https://github.com/'+h.REPO+'.git')
        h.fork()
        h.run('git','remote','set-url','--push','personal','https://github.com/meshcore-dev/MeshCore.git')
        with self.assertRaises(RuntimeError):
            h.fork()
        Path('repo').mkdir()
        Path(h.GUIDE).write_bytes(b'one')
        os.chdir('repo')
        Path(h.GUIDE).write_bytes(b'two')
        with self.assertRaises(RuntimeError):
            h.guide()
        os.environ['RELEASE_GUIDE']=h.GUIDE
        self.assertEqual(h.guide().read_bytes(), b'two')

    def test_push_rejects_existing_tag_and_moved_main(self):
        nums = h.versions()
        tag = h.tag_for(nums)
        h.run('git','tag',tag)
        h.run('git','commit','-qm','changed','--allow-empty')
        with patch.object(h,'fetch',return_value=self.base), patch.object(h,'network_git') as network:
            with self.assertRaisesRegex(RuntimeError,'elsewhere'):
                h.push(tag,nums)
            network.assert_not_called()


if __name__ == '__main__':
    unittest.main()
