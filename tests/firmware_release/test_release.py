#!/usr/bin/env python3
"""Offline release-workflow tests. No GitHub connection or actual firmware build."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import os
import json
import shutil
import unittest
import zipfile
from types import SimpleNamespace

HELPER = Path(__file__).resolve().parents[2] / 'tools/firmware_release.py'
spec = importlib.util.spec_from_file_location('release', HELPER)
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)


class Workflow(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.oldcwd = Path.cwd()
        self.root = Path(self.tmp.name) / 'source'
        self.root.mkdir()
        os.chdir(self.root)
        subprocess.run(['git', 'init', '-q'], check=True)
        (self.root / '.gitignore').write_text('.pio/\n')
        (self.root / 'platformio.ini').write_text('[env:sample]\n')
        subprocess.run(['git', 'add', '.'], check=True)
        subprocess.run(['git', '-c', 'user.name=Test', '-c', 'user.email=test@example.com',
                        'commit', '-qm', 'fixture'], check=True)
        self.destination = Path(self.tmp.name) / 'releases/test-1'
        self.args = SimpleNamespace(tag='test-1', repo='lmartini/meshcore-loraota', pio='mockpio', gh='mockgh',
                                    item=['ESP|bin|ESP-v1|', 'NRF|zip|NRF-v1|bin'])
        self.realrun = r.run
        self.calls = []
        self.server = Path(self.tmp.name) / 'server'
        self.server.mkdir()
        self.failbuild = self.failupload = self.wrongtag = self.corruptdownload = self.staleclean = False
        self.existing = False
        r.run = self.mockrun

    def tearDown(self):
        r.run = self.realrun
        os.chdir(self.oldcwd)
        self.tmp.cleanup()

    def mockrun(self, *args, capture=False):
        args = list(map(str, args)); self.calls.append(args)
        if args[0] == 'git':
            return self.realrun(*args, capture=capture)
        if args[0] == 'mockpio':
            if args[1] == '--version': return 'PlatformIO test'
            env = args[args.index('-e')+1]; folder=Path('.pio/build')/env
            if 'clean' in args:
                if not self.staleclean: shutil.rmtree(folder, ignore_errors=True)
                return ''
            if self.failbuild: raise RuntimeError('simulated compile failure')
            folder.mkdir(parents=True, exist_ok=True)
            if env=='ESP': (folder/'firmware.bin').write_bytes(b'fresh ESP image')
            else:
                with zipfile.ZipFile(folder/'firmware.zip', 'w') as z: z.writestr('firmware.bin', b'fresh NRF image')
            return ''
        if args[1:3] == ['repo','view']: return 'PUBLIC'
        if args[1] == 'api':
            if '/git/ref/' in args[2]: return json.dumps({'object':{'type':'tag','sha':'annotated'}})
            sha = '0'*40 if self.wrongtag else self.realrun('git','rev-parse','HEAD',capture=True).strip()
            return json.dumps({'object':{'type':'commit','sha':sha}})
        action=args[2]
        if action=='create':
            if self.existing: raise RuntimeError('release already exists')
            self.existing=True;return ''
        if action=='upload':
            if self.failupload: raise RuntimeError('simulated upload failure')
            for filename in args[6:]: shutil.copyfile(filename, self.server/Path(filename).name)
            return ''
        if action=='download':
            dst=Path(args[args.index('--dir')+1])
            for p in self.server.iterdir(): shutil.copyfile(p,dst/p.name)
            if self.corruptdownload: (dst/'ESP-v1.bin').write_bytes(b'bad')
            return ''
        return ''

    def build(self): r.build(self.args,self.destination)
    def published(self): return any(x[1:3]==['release','edit'] for x in self.calls)

    def test_complete_and_publish(self):
        self.build(); m=r.verify(self.destination)
        self.assertEqual(len(m['artifacts']),3)
        self.assertEqual((self.destination/'NRF-v1.bin').read_bytes(),b'fresh NRF image')
        self.assertFalse(any(x[0]=='mockgh' for x in self.calls))
        r.publish(self.args,self.destination); self.assertTrue(self.published())
        with self.assertRaises(RuntimeError): r.publish(self.args,self.destination)

    def test_embedded_receiver_version(self):
        image = Path('firmware.bin')
        stem = 'RAK_4631_sensor-v1.19.0-LoraOTA-v2.7.3'
        image.write_bytes(b'prefix\0v1.19.0-RAK4631-Sensor-IO-v2.7.2\0')
        with self.assertRaisesRegex(RuntimeError, 'expected firmware version'):
            r.check_receiver_version('RAK_4631_sensor', stem, image)
        image.write_bytes(b'prefix\0v1.19.0-RAK4631-Sensor-IO-v2.7.3\0')
        r.check_receiver_version('RAK_4631_sensor', stem, image)
        with self.assertRaisesRegex(RuntimeError, 'expected firmware version'):
            r.check_receiver_version('SenseCap_Solar_repeater_loraota', stem, image)
        image.write_bytes(b'v1.19.0-LoraOTA-v2.7.3\0')
        r.check_receiver_version('SenseCap_Solar_repeater_loraota', stem, image)

    def test_hsm_matrix(self):
        def specs(profile):
            root = HELPER.parents[1]
            lines = subprocess.check_output(['make', '-s', '--no-print-directory', 'hsm-list',
                                              'HSM_PROFILE=' + profile], cwd=root, text=True)
            return [line.split('|') for line in lines.splitlines()]
        full, core = specs('all'), specs('core')
        self.assertEqual(len(full), 132)
        self.assertEqual(len(core), 16)
        self.assertTrue(all(item in full for item in core))
        for entries, count in [(full, 138), (core, 21)]:
            names = set()
            self.assertEqual(len(entries), len({x[0] for x in entries}))
            for env, ext, stem, extract in entries:
                self.assertIn('_hsm_', env)
                self.assertTrue(stem.startswith(env))
                names.add(stem + '.' + ext)
                if extract:
                    self.assertEqual((ext, extract), ('zip', 'bin'))
                    names.add(stem + '.bin')
            self.assertEqual(len(names), count)
        primary = {e: (ext, extract) for e, ext, stem, extract in core}
        for board in ['Xiao_nrf52', 'SenseCap_Solar', 'RAK_3401', 'RAK_4631', 'ProMicro_E22_900M33S']:
            self.assertEqual(primary[board + '_hsm_repeater'], ('zip', 'bin'))
        self.assertEqual(primary['Xiao_S3_WIO_hsm_repeater'], ('bin', ''))
        self.assertIn(('WioTrackerL1_hsm_repeater', 'zip', ''),
                      [(e, ext, extract) for e, ext, stem, extract in full])

    def test_optional_hsm_error_reported(self):
        env = 'optional_hsm_repeater'
        self.args.item.append(env + '|bin|' + env + '_v1.19.0-HSMv1-v2.9.1|')
        self.args.optional_hsm = [env]
        def fail_optional(*cmd, **kwargs):
            if env in cmd and 'clean' not in cmd:
                raise subprocess.CalledProcessError(1, cmd)
            return self.mockrun(*cmd, **kwargs)
        r.run = fail_optional
        self.build()
        manifest = r.verify(self.destination)
        self.assertEqual(manifest['unavailable_hsm'], [env])
        self.assertFalse(any(a['environment'] == env for a in manifest['artifacts']))
        self.assertIn(env, (self.destination / 'RELEASE_NOTES.md').read_text())

    def test_hsm_versions(self):
        for role, release in [('repeater', '2.8.2'), ('companion_ble', '3.7.2')]:
            env = 'board_hsm_' + role
            version = 'v1.19.0-' + ('HSMv1' if role == 'repeater' else 'hsm') + '-v' + release
            stem = env + '-' + version
            image = Path('firmware.bin')
            image.write_bytes(version.encode() + b'\0')
            r.check_receiver_version(env, stem, image)
            with self.assertRaisesRegex(RuntimeError, 'expected firmware version'):
                r.check_receiver_version(env, stem + '1', image)
            with zipfile.ZipFile('firmware.zip', 'w') as archive:
                archive.write(image)
            r.check_receiver_version(env, stem, Path('firmware.zip'))

    def test_hsm_zip_only_rejects_wrong_image(self):
        self.args.item = ['board_hsm_companion_ble|zip|board_hsm_companion_ble_v1.19.0-hsm-v3.7.2|']
        with self.assertRaisesRegex(RuntimeError, 'expected firmware version'):
            self.build()
        self.assertFalse(self.destination.exists())

    def test_failed_build_no_release(self):
        self.failbuild=True
        with self.assertRaises(RuntimeError): self.build()
        self.assertFalse(self.destination.exists())
        self.assertFalse(list(self.destination.parent.glob('.release-building-*')))

    def test_dirty_source(self):
        Path('unexpected.cpp').write_text('untracked')
        with self.assertRaises(RuntimeError): self.build()
        self.assertFalse(any(x[0]=='mockpio' for x in self.calls))

    def test_stale_and_duplicate_outputs(self):
        p=Path('.pio/build/ESP/firmware.bin');p.parent.mkdir(parents=True);p.write_bytes(b'old')
        self.staleclean=True
        with self.assertRaises(RuntimeError): self.build()
        self.assertFalse(self.destination.exists())
        self.staleclean=False;self.args.item.append('OTHER|bin|ESP-v1|')
        with self.assertRaises(RuntimeError): self.build()

    def test_local_corruption(self):
        self.build();(self.destination/'ESP-v1.bin').write_bytes(b'changed')
        with self.assertRaises(RuntimeError): r.publish(self.args,self.destination)
        self.assertFalse(any(x[0]=='mockgh' for x in self.calls))

    def test_wrong_remote_tag(self):
        self.build();self.wrongtag=True
        with self.assertRaises(RuntimeError):r.publish(self.args,self.destination)
        self.assertFalse(self.existing)

    def test_failed_upload_stays_draft(self):
        self.build();self.failupload=True
        with self.assertRaises(RuntimeError):r.publish(self.args,self.destination)
        self.assertTrue(self.existing);self.assertFalse(self.published())

    def test_corrupt_download_stays_draft(self):
        self.build();self.corruptdownload=True
        with self.assertRaises(RuntimeError):r.publish(self.args,self.destination)
        self.assertFalse(self.published())

    def test_extra_asset_rejected(self):
        self.build();(self.destination/'old.bin').write_bytes(b'stale')
        with self.assertRaises(RuntimeError):r.verify(self.destination)

    def test_committed_changes_in_release_notes(self):
        notes = Path('docs/releases/test-1.md')
        notes.parent.mkdir(parents=True)
        notes.write_text('## Changes\n\n- board.cpp: Timestamp reboot replies.\n')
        self.realrun('git', 'add', str(notes))
        self.realrun('git', '-c', 'user.name=Test', '-c', 'user.email=test@example.com',
                     'commit', '-qm', 'release notes')
        self.build()
        r.verify(self.destination)
        self.assertIn(notes.read_text().strip(), (self.destination/'RELEASE_NOTES.md').read_text())
        r.publish(self.args,self.destination)
        self.assertEqual((self.server/'RELEASE_NOTES.md').read_bytes(),
                         (self.destination/'RELEASE_NOTES.md').read_bytes())
        self.assertTrue(self.published())

    def test_ignored_untracked_notes_rejected(self):
        ignore = Path('.gitignore')
        ignore.write_text(ignore.read_text() + 'docs/releases/\n')
        self.realrun('git', 'add', '.gitignore')
        self.realrun('git', '-c', 'user.name=Test', '-c', 'user.email=test@example.com',
                     'commit', '-qm', 'ignore fixture')
        notes = Path('docs/releases/test-1.md')
        notes.parent.mkdir(parents=True)
        notes.write_text('Uncommitted notes')
        with self.assertRaises(subprocess.CalledProcessError): self.build()
        self.assertFalse(self.destination.exists())

if __name__=='__main__':unittest.main()
