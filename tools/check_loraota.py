#!/usr/bin/env python3
"""Audit PlatformIO receiver targets and check the application payload sent over LoRa."""
import argparse
import configparser
import json
from pathlib import Path
import re
import subprocess
import zipfile

if __package__:
    from .prepare_lora_sender import ESP32_BOARDS, S3_PROFILES, validate
else:
    from prepare_lora_sender import ESP32_BOARDS, S3_PROFILES, validate

# Generated HSM entries explicitly identify their receiver-capable legacy
# parent. A plain WIO or SenseCAP environment is intentionally excluded.
RECEIVERS = {'Xiao_S3_WIO_sensor_loraota': 3233, 'RAK_3401_sensor': 3401,
             'RAK_4631_sensor': 4631, 'Xiao_nrf52_sensor': 52840}
PARENTS = {}
PROFILES = {}


def register_receivers():
    targets = configparser.ConfigParser(interpolation=None, strict=True)
    with (Path(__file__).resolve().parents[1] / 'hsm/targets.ini').open() as source:
        targets.read_file(source)
    legacy_ids = {'Xiao_S3_WIO': 3233, 'Heltec_E290': 2900, 'Heltec_E290_2W': 2902,
                  'ProMicro_E22_900M33S': 9033, 'RAK_3401': 3401, 'RAK_4631': 4631,
                  'SenseCap_Solar': 52840, 'Xiao_nrf52': 52840}
    for section in targets.sections():
        parent = targets[section].get('custom_loraota_parent')
        if not parent:
            continue
        child = section[4:]
        if targets[section]['extends'] != 'env:' + parent:
            raise ValueError(f'{child}: mismatched receiver parent')
        PARENTS[child] = parent
        # Hardware identifiers remain stable across bridge and display options.
        base = parent.split('_repeater')[0]
        if base in legacy_ids:
            board = legacy_ids[base]
        else:
            profile = base.replace('_without_display', '')
            board = S3_PROFILES[profile][0]
            PROFILES[child] = PROFILES[parent] = profile
        RECEIVERS[parent] = RECEIVERS[child] = board


register_receivers()


def server(env):
    return re.search(r'_(repeater|sensor)(_|$)', env, re.I) is not None


def expected_board(env):
    board = RECEIVERS.get(env)
    if board is None and server(env) and '_hsm_' not in env:
        raise ValueError(f'{env}: no LoRaOTA receiver registered for this release target')
    return board


def check_image(env, path):
    expected = expected_board(env)
    if expected is None:  # Companion or relay-only HSM configuration.
        return
    if path.suffix == '.zip':
        with zipfile.ZipFile(path) as archive:
            if archive.namelist().count('firmware.bin') != 1:
                raise ValueError(f'{env}: expected one firmware.bin in the DFU ZIP')
            data = archive.read('firmware.bin')
    else:
        data = path.read_bytes()
    # A version string, the sender's marker text or CLI help alone is insufficient.
    try:
        board, _ = validate(data)
    except ValueError as exc:
        raise ValueError(f'{env}: {exc}') from exc
    if board != expected:
        raise ValueError(f'{env}: LoRaOTA board {board}, expected {expected}')
    if b'start loraota' not in data or b'OK loraota ' not in data:
        raise ValueError(f'{env}: missing LoRaOTA start command or confirmation')
    if board in ESP32_BOARDS and b'loraota status' not in data:
        raise ValueError(f'{env}: missing ESP32 LoRaOTA status command')


def audit(config, selection):
    targets = {}
    for section, entries in config:
        if not section.startswith('env:'):
            continue
        values = dict(entries)
        sources = ' '.join(values.get('build_src_filter', []))
        # Some upstream boards have nonstandard names. Match their application
        # source too, without counting companions that only link lora_sender.
        if server(section[4:]) or re.search(r'examples/simple_(repeater|sensor)(?:/?|/\*[^>]*)>', sources):
            targets[section[4:]] = values
    selected = {e for e in selection if server(e)}
    for env in selected:
        expected_board(env)
    missing = (selected | set(RECEIVERS)) - targets.keys()
    if missing:
        raise ValueError('Missing PlatformIO environments: ' + ', '.join(sorted(missing)))
    for env, values in targets.items():
        flags = ' '.join(values['build_flags'])
        sources = ' '.join(values['build_src_filter'])
        board = RECEIVERS.get(env)
        if ('MESHCORE_LORA_OTA=1' in flags) != bool(board):
            raise ValueError(f'{env}: inconsistent LoRaOTA build flag and receiver list')
        if not board:
            continue
        esp = board in ESP32_BOARDS
        source = 'helpers/esp32/LoraOTA.cpp' if esp else 'helpers/nrf52/LoraOTA.cpp'
        if source not in sources or ('MESHCORE_ESP32_LORA_OTA=1' in flags) != esp:
            raise ValueError(f'{env}: missing receiver source or wrong platform flags')
        if esp and 'helpers/esp32/lora_ota/Receiver.cpp' not in sources:
            raise ValueError(f'{env}: missing ESP32 receiver engine')
        if env in PARENTS:
            parent = PARENTS[env]
            base = targets[parent]
            shared = ('board', 'board_build.partitions', 'board_build.ldscript',
                      'board_upload.maximum_size', 'board_upload.flash_size', 'build_unflags')
            if (values.get('custom_loraota_parent') != parent or
                    values.get('extends') != ['env:' + parent] or
                    any(values.get(k) != base.get(k) for k in shared)):
                raise ValueError(f'{env}: receiver differs from {parent}')
            # HSM may append its transport flags and sources to the parent.
            for key in ('build_flags', 'build_src_filter'):
                if values[key][:len(base[key])] != base[key]:
                    raise ValueError(f'{env}: failed to inherit {key} from {parent}')
        if esp:
            for src in ('Protocol.cpp', 'Sha256.cpp'):
                if 'lora_sender/' + src not in sources:
                    raise ValueError(f'{env}: missing {src}')
            if env in PROFILES:
                name = PROFILES[env]
                _, mb, drive = S3_PROFILES[name]
                if (re.findall(r'\bLOTA_S3_PROFILE=(\w+)', flags) != ['Profile_' + name] or
                        re.findall(r'\bLORA_TX_POWER=(\d+)', flags) != [str(drive)] or
                        values.get('board_build.partitions') != f'default_{mb}MB.csv' or
                        '--undefined=esp32_s3_lora_ota_marker' not in flags):
                    raise ValueError(f'{env}: wrong S3 profile, drive, marker or partition layout')
        if board == 3233 and values.get('board_build.partitions') != 'variants/xiao_s3_wio/lora_ota_8MB.csv':
            raise ValueError(f'{env}: wrong XIAO S3 partition layout')
        if not esp and not values.get('board_build.ldscript', '').endswith('_lora.ld'):
            raise ValueError(f'{env}: missing nRF52 LoRaOTA linker layout')
    receivers = selected.intersection(RECEIVERS)
    print(f'Checked {len(targets)} PlatformIO repeater/sensor configurations. '
          f'Makefile selects {len(receivers)} receivers and {len(selected - receivers)} HSM relays without receivers.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pio', default='pio')
    parser.add_argument('--audit', nargs='+')
    parser.add_argument('image', nargs='*', help='environment and BIN or DFU ZIP')
    args = parser.parse_args()
    try:
        if args.audit:
            config = subprocess.check_output([args.pio, 'project', 'config', '--json-output'])
            audit(json.loads(config), args.audit)
        elif len(args.image) == 2:
            check_image(args.image[0], Path(args.image[1]))
        else:
            parser.error('Specify --audit ENV ... or ENV IMAGE')
    except (OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as exc:
        raise SystemExit(f'LoRaOTA validation failed: {exc}')
