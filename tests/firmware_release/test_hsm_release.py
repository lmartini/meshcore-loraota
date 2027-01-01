"""Exercise version changes, remote sync and publication gates without GitHub."""
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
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
