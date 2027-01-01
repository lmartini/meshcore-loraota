#!/usr/bin/env python3
"""Prepare firmware and a session file on the E290 USB volume (stdlib only)."""
import argparse
import getpass
import hashlib
import os
from pathlib import Path
import re
import struct
import zipfile

START, END, MAILBOX = 0x26000, 0xD4000, 0x2003FF80

ESP32_BOARDS = {3233: 'XIAO S3 WIO', 2900: 'E290', 2902: 'E290 2W'}
# Use the firmware registry so command-line senders and receiver checks cannot
# disagree with the companion and HSM last hop about IDs or image limits.
S3_PROFILES = {}
_table = Path(__file__).resolve().parents[1] / 'examples/simple_sensor/lora_sender/S3Boards.def'
for _line in _table.read_text().splitlines():
    if not _line.strip() or _line.startswith('//'):
        continue
    _m = re.fullmatch(r'LOTA_S3\((\w+), (\d+), (8|16), (\d+), "([^"]+)"\)', _line)
    if not _m:
        raise ValueError('Malformed S3 profile: ' + _line)
    _key, _id, _mb, _drive, _label = _m.groups()
    if _key in S3_PROFILES or int(_id) in (*ESP32_BOARDS, 4631, 3401, 52840, 9033, 0):
        raise ValueError('Duplicate or invalid S3 profile: ' + _line)
    ESP32_BOARDS[int(_id)] = _label
    S3_PROFILES[_key] = (int(_id), int(_mb), int(_drive))

def app_start(board):
    return 0x10000 if board in ESP32_BOARDS else 0x27000 if board == 52840 else START

def validate(image):
    if not 224 <= len(image) <= 0x330000:
        raise ValueError('Image size is outside the paired bootloader limits')
    sp, pc = struct.unpack_from('<II', image)
    esp = image[0] == 0xe9 and 1 <= image[1] <= 16 and image[12:14] == b'\x09\x00' and image[32:36] == b'\x32\x54\xcd\xab'
    if not esp and not (0x20006000 < sp <= MAILBOX and sp % 8 == 0 and pc & 1):
        raise ValueError('Not a paired nRF52/ESP32-S3 application binary (do not use UF2 or a merged image)')
    markers=[]
    for offset in range(0,len(image)-31,4):
        if image[offset:offset+16] == b'MeshCoreLoRaOTA1':
            magic, abi, board, start, reserved = struct.unpack_from('<16sIIII',image,offset)
            if abi != 1:
                continue # ordinary marker text inside the ESP32 receiver
            if (start,reserved)!=(app_start(board),0) or board not in (3401,4631,52840,9033,*ESP32_BOARDS):
                raise ValueError('Unsupported application marker')
            markers.append(board)
    if len(markers)!=1:
        raise ValueError('Missing or duplicate paired LoRa OTA application marker')
    start=app_start(markers[0])
    limit = 0x330000 if markers[0] in ESP32_BOARDS else END-start
    if len(image)>limit or esp != (markers[0] in ESP32_BOARDS) or (not esp and not start+8 <= (pc & ~1) < start+len(image)):
        raise ValueError('Image does not match the board flash layout')
    return markers[0], hashlib.sha256(image).hexdigest()

def session_line(reply):
    reply=reply.strip()
    match=re.fullmatch(r'OK loraota (\d{3}(?:\.\d{1,6})?) \d+s; starts in 10s; key=([0-9a-fA-F]{32})',reply)
    if not match:
        match=re.fullmatch(r'session (\d{3}(?:\.\d{1,6})?) ([0-9a-fA-F]{32})',reply)
    if not match:
        raise ValueError('Paste the complete target CLI reply or a session <MHz> <key> line')
    frequency,key=match.groups()
    whole,_,fraction=frequency.partition('.')
    hz=int(whole)*1000000+int(fraction.ljust(6,'0') or '0')
    if not 863000000 <= hz <= 928000000 or not any(bytes.fromhex(key)):
        raise ValueError('Invalid frequency or session key')
    return f'session {hz//1000000}.{hz%1000000:06d} {key.lower()}\n'

def write_file(path,data,replace=False):
    if path.exists() and not replace:
        raise FileExistsError(f'{path.name} exists; use another --name or --replace')
    temporary=path.with_suffix('.NEW')
    if temporary.exists():
        raise FileExistsError(f'Remove stale {temporary.name} after checking its contents')
    try:
        with temporary.open('xb') as stream:
            stream.write(data); stream.flush(); os.fsync(stream.fileno())
        os.replace(temporary,path)
    except Exception:
        temporary.unlink(missing_ok=True)
        raise

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('drive',type=Path,help='mounted E290 USB volume')
    parser.add_argument('--image',type=Path,help='paired application .bin or PlatformIO firmware.zip')
    parser.add_argument('--name',help='destination filename, e.g. RAK4631_REPEATER.bin')
    parser.add_argument('--session',action='store_true',help='prompt for the target CLI reply and write SESSION.TXT')
    parser.add_argument('--replace',action='store_true',help='replace an existing firmware file of the same name')
    args=parser.parse_args()
    if not args.image and not args.session: parser.error('specify --image, --session, or both')
    if not args.drive.is_dir(): parser.error('drive must be the mounted E290 volume directory')
    try:
        if args.image:
            if args.image.suffix.lower()=='.zip':
                with zipfile.ZipFile(args.image) as archive:
                    image=archive.read('firmware.bin')
            else:
                image=args.image.read_bytes()
            board,digest=validate(image)
            name=args.name or args.image.stem+'.bin'
            if name!=Path(name).name or not name.lower().endswith('.bin') or len(name.encode())>=96 or '/' in name or '\\' in name:
                raise ValueError('--name must be a plain .bin filename under 96 bytes')
            write_file(args.drive/name,image,args.replace)
            label=ESP32_BOARDS[board] if board in ESP32_BOARDS else 'XIAO' if board==52840 else f'RAK{board}'
            print(f'{name}: {label}, {len(image)} bytes, SHA256 {digest}')
        if args.session:
            reply=getpass.getpass('Paste target CLI reply (hidden): ')
            write_file(args.drive/'SESSION.TXT',session_line(reply).encode('ascii'),True)
            print('Session saved; key is stored in plaintext on this USB volume.')
        print('Safely eject the drive in the OS, then choose Send firmware on the E290.')
    except (OSError,ValueError,KeyError,zipfile.BadZipFile) as error:
        parser.exit(1,f'Error: {error}\n')
if __name__=='__main__':
    main()
