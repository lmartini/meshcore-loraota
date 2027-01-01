#!/usr/bin/env python3
"""Offline release-workflow tests. No GitHub connection or actual firmware build."""
import sys
import shlex
import struct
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
sys.path.insert(0, str(HELPER.parents[1]))
from tools import firmware_release as r
from tools import check_loraota as ota
from tools import hsm_release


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

    def mockrun(self, *args, capture=False, **kwargs):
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

    def test_receiver_selection_and_aliases(self):
        def dry(*goals):
            return subprocess.check_output(['make', '-n', '--no-print-directory', *goals],
                                           cwd=HELPER.parents[1], text=True)
        args = shlex.split(dry('release-build', 'RELEASE_TAG=check', 'HSM_PROFILE=all'))
        entries = [args[i+1].split('|') for i, arg in enumerate(args) if arg == '--item']
        selected = {e for e, _, _, _ in entries if ota.expected_board(e)}
        self.assertEqual(len(selected), 104)
        for role in ('repeater', 'sensor'):
            alias = 'Xiao_S3_WIO_' + role
            receiver = alias + '_loraota'
            self.assertIn(receiver, selected)
            self.assertNotIn(alias, {e for e, _, _, _ in entries})
            self.assertIn(f'run -e "{receiver}"', dry(alias))
            install = dry('install-' + alias)
            self.assertIn(f'.pio/build/{receiver}/firmware.bin', install)
            self.assertIn(alias + '_v1.19.0-LoraOTA-', install)
            clean = dry('clean-' + alias)
            self.assertIn(f'run -e "{receiver}" -t clean', clean)
            self.assertNotIn('check_loraota.py', clean)
            with self.assertRaisesRegex(ValueError, 'no LoRaOTA receiver'):
                ota.expected_board(alias)
        self.assertEqual(ota.expected_board('Xiao_S3_WIO_hsm_repeater_bridge_espnow'), 3233)
        self.assertEqual(len(ota.PARENTS), 51)
        self.assertEqual(len(ota.S3_PROFILES), 18)
        self.assertEqual(set(ota.PROFILES.values()), set(ota.S3_PROFILES))
        for hsm, parent in ota.PARENTS.items():
            self.assertIn(parent, selected)
            self.assertIn(hsm, selected)
            self.assertEqual(ota.expected_board(parent), ota.expected_board(hsm))
        self.assertNotEqual(ota.expected_board('Xiao_S3_repeater'), 3233)
        self.assertIsNone(ota.expected_board('Heltec_t114_hsm_repeater'))
        self.assertEqual(ota.expected_board('Heltec_E290_2W_hsm_repeater_bridge_espnow'), 2902)
        self.assertEqual(ota.expected_board('RAK_4631_hsm_repeater_ethernet'), 4631)
        self.assertEqual(ota.expected_board('Heltec_T190_repeater_'), 4006)

    def test_receiver_image_requires_board_and_command(self):
        env = 'Xiao_S3_WIO_sensor_loraota'
        image = Path('firmware.bin')
        data = bytearray(256)
        data[:2] = bytes([0xe9, 2])
        data[12] = 9
        data[32:36] = bytes.fromhex('3254cdab')
        data.extend(b'v1.19.0-LoraOTA-v2.8.2\0')
        image.write_bytes(data)
        with self.assertRaisesRegex(ValueError, 'marker'):
            ota.check_image(env, image)
        struct.pack_into('<16sIIII', data, 64, b'MeshCoreLoRaOTA1', 1, 3233, 0x10000, 0)
        image.write_bytes(data)
        with self.assertRaisesRegex(ValueError, 'start command'):
            ota.check_image(env, image)
        data.extend(b'start loraota\0OK loraota %lu\0loraota status\0')
        image.write_bytes(data)
        ota.check_image(env, image)
        ota.check_image('Xiao_S3_WIO_hsm_repeater', image)
        with self.assertRaisesRegex(ValueError, 'expected 2900'):
            ota.check_image('Heltec_E290_repeater', image)

    def test_nrf_receiver_zip(self):
        data = bytearray(256)
        struct.pack_into('<II', data, 0, 0x20020000, 0x26009)
        struct.pack_into('<16sIIII', data, 64, b'MeshCoreLoRaOTA1', 1, 4631, 0x26000, 0)
        data.extend(b'start loraota\0OK loraota %lu\0')
        image = Path('firmware.zip')
        with zipfile.ZipFile(image, 'w') as z:
            z.writestr('firmware.bin', data)
        ota.check_image('RAK_4631_sensor', image)
        with self.assertRaisesRegex(ValueError, 'expected 3401'):
            ota.check_image('RAK_3401_repeater', image)

    def test_release_rejects_plain_xiao(self):
        self.args.item = ['Xiao_S3_WIO_repeater|bin|Xiao_S3_WIO_repeater_v1.19.0-LoraOTA-v2.8.2|']
        with self.assertRaisesRegex(ValueError, 'no LoRaOTA receiver'):
            self.build()
        self.assertFalse(self.destination.exists())

    def test_combined_selection(self):
        rep, comp, legacy_number = hsm_release.versions(HELPER.parents[1] / hsm_release.HEADER)
        for profile, count, files in [('all', 185, 204), ('core', 28, 39)]:
            def make(*goals):
                return subprocess.check_output(['make', '--no-print-directory', *goals,
                                                'HSM_PROFILE=' + profile], cwd=HELPER.parents[1], text=True)
            rows = make('-s', 'release-list-combined').splitlines()
            build = shlex.split(make('-n', 'release-build-combined', 'HSM_ALLOW_PARTIAL=1'))
            self.assertEqual(rows, [build[i+1] for i,a in enumerate(build) if a == '--item'])
            optional = {build[i+1] for i,a in enumerate(build) if a == '--optional-hsm'}
            self.assertEqual(len(optional), 116 if profile == 'all' else 0)
            self.assertTrue(all('_hsm_repeater' in env for env in optional))
            self.assertEqual(len(rows), count)
            self.assertEqual(sum(1+int(row.endswith('|bin')) for row in rows), files)
            legacy = [x.split('|') for x in rows if '_hsm_' not in x]
            self.assertEqual(len(legacy), 53 if profile == 'all' else 12)
            for env, _, stem, _ in legacy:
                self.assertTrue(ota.expected_board(env))
                self.assertTrue(stem.endswith('v1.19.0-LoraOTA-v' + legacy_number))
            for env, _, stem, _ in (x.split('|') for x in rows if '_hsm_' in x):
                self.assertTrue(stem.endswith('v1.19.0-HSMv1-v' + rep if '_repeater' in env
                                              else 'v1.19.0-hsm-v' + comp))

    def test_one_guide(self):
        self.args.guide = self.root.parent / 'saved.pdf'
        self.args.guide.write_bytes(b'%PDF-broken')
        with self.assertRaisesRegex(RuntimeError, 'user guide'):
            self.build()
        self.assertFalse(self.destination.exists())
        self.args.guide.write_bytes(b'%PDF-1.4\n%%EOF\n')
        self.build()
        doc = [a for a in r.verify(self.destination)['artifacts'] if a['file'].endswith('.pdf')]
        self.assertEqual([a['file'] for a in doc], ['HSMv1-User-Guide.pdf'])
        self.assertIn('/test-1/HSMv1-User-Guide.pdf', (self.destination/'RELEASE_NOTES.md').read_text())

    def test_legacy_zip_version(self):
        f = Path('test.zip')
        with zipfile.ZipFile(f, 'w') as archive:
            archive.writestr('firmware.bin', b'v1.19.0-RAK4631-Sensor-IO-v2.8.3\0')
        r.check_receiver_version('RAK_4631_sensor', 'test-v1.19.0-LoraOTA-v2.8.3', f)
        with self.assertRaisesRegex(RuntimeError, 'expected firmware version'):
            r.check_receiver_version('RAK_4631_sensor', 'test-v1.19.0-LoraOTA-v2.8.2', f)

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
        for entries, count in [(full, 141), (core, 21)]:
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

    def test_parallel_limits_and_cache(self):
        from threading import Barrier
        from unittest.mock import patch
        from tools.firmware_build import limits
        with patch.dict(os.environ, BUILD_CPUS='32', BUILD_WORKERS='', PLATFORMIO_BUILD_DIR='',
                        PLATFORMIO_BUILD_CACHE_DIR='/tmp/meshcore-test-cache'):
            self.assertEqual(limits(185), (32, 4, 8))
            self.assertEqual(limits(1), (32, 1, 32))
            self.args.item += ['EXTRA1|zip|extra1|', 'EXTRA2|zip|extra2|']
            # A serial implementation or an early artifact pickup fails here.
            barrier = Barrier(4, timeout=10)
            caches = {}
            def concurrent(*cmd, **opts):
                if cmd[:2] == ('mockpio', 'run'):
                    name = cmd[cmd.index('-e')+1]
                    self.assertEqual(cmd[cmd.index('-j')+1], '8')
                    self.assertIn('--disable-auto-clean', cmd)
                    cache = opts['env']['PLATFORMIO_BUILD_CACHE_DIR']
                    if 'clean' in cmd:
                        caches[name] = cache
                    else:
                        self.assertEqual(caches[name], cache)
                        barrier.wait()
                return self.mockrun(*cmd, **opts)
            r.run = concurrent
            self.build()
            self.assertEqual(len(set(caches.values())), 4)
            m = r.verify(self.destination)
            self.assertEqual([a['environment'] for a in m['artifacts']],
                             ['ESP', 'NRF', 'NRF', 'EXTRA1', 'EXTRA2'])
            os.environ['BUILD_WORKERS'] = '1'
            self.assertEqual(limits(100), (32, 1, 32))
            os.environ.update(BUILD_CPUS='3', BUILD_WORKERS='12')
            self.assertEqual(limits(100), (3, 3, 1))
            os.environ['BUILD_CPUS'] = '0'
            with self.assertRaises(ValueError):
                limits(4)

    def test_required_failure_stops_queue(self):
        from unittest.mock import patch
        from threading import Barrier
        self.args.item.extend(f'WAIT{i}|zip|wait{i}|' for i in range(12))
        barrier = Barrier(2, timeout=10)
        started = []
        def fail(*cmd, **opts):
            if cmd[:2] == ('mockpio', 'run') and 'clean' not in cmd:
                started.append(cmd[cmd.index('-e')+1])
                barrier.wait()
                raise subprocess.CalledProcessError(1, cmd)
            return self.mockrun(*cmd, **opts)
        r.run = fail
        with patch.dict(os.environ, BUILD_CPUS='32', BUILD_WORKERS='2'):
            with self.assertRaises(subprocess.CalledProcessError):
                self.build()
        self.assertEqual(set(started), {'ESP','NRF'})
        self.assertFalse(self.destination.exists())
        self.assertFalse(list(self.destination.parent.glob('.release-building-*')))

    def test_optional_interruption_aborts_release(self):
        env = 'optional_hsm_repeater'
        self.args.item.append(env + '|bin|test|')
        self.args.optional_hsm = [env]
        def interrupt(*cmd, **opts):
            if env in cmd and 'clean' not in cmd:
                raise subprocess.CalledProcessError(-2, cmd)
            return self.mockrun(*cmd, **opts)
        r.run = interrupt
        with self.assertRaises(subprocess.CalledProcessError):
            self.build()
        self.assertFalse(self.destination.exists())

    def test_make_batches(self):
        def dry(*goals):
            args = subprocess.check_output(['make','-n','--no-print-directory', *goals],
                                           cwd=HELPER.parents[1], text=True)
            self.assertEqual(args.count('tools/firmware_build.py'), 1)
            self.assertNotIn(' run -e ', args)
            return [s.split('|')[0] for s in shlex.split(args.splitlines()[0]) if s.count('|')==3]
        self.assertEqual(len(dry('hsm')), 132)
        self.assertEqual(len(dry('install-hsm','HSM_PROFILE=core')), 16)
        self.assertEqual(len(dry('hsm-companion')), 6)
        self.assertEqual(len(dry('all')), 191)
        self.assertEqual(len(dry('install')), 191)
        self.assertEqual(len(dry('Heltec_v3_repeater','Heltec_v3_hsm_repeater')), 2)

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
