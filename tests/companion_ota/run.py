#!/usr/bin/env python3
"""Cross-language test against the actual paired bootloader implementation."""
import argparse, pathlib, subprocess, tempfile
root=pathlib.Path(__file__).resolve().parents[2]
p=argparse.ArgumentParser();p.add_argument('--bootloader',type=pathlib.Path,required=True);a=p.parse_args()
b=a.bootloader.resolve()/'src/lora_ota'
s=root/'examples/simple_sensor/lora_sender'
c=root/'examples/companion_radio/lora_ota'
flags=['-Wall','-Wextra','-Werror','-g','-fsanitize=undefined','-fno-sanitize-recover=all']
with tempfile.TemporaryDirectory() as tmp:
 tmp=pathlib.Path(tmp)
 subprocess.run(['cc','-std=c11',*flags,'-I'+str(b),'-I'+str(b/'vendor/sha256'),'-c',str(b/'receiver.c'),'-o',str(tmp/'receiver.o')],check=True)
 subprocess.run(['cc','-std=c11',*flags,'-c',str(b/'vendor/sha256/sha256.c'),'-o',str(tmp/'sha.o')],check=True)
 subprocess.run(['c++','-std=c++11',*flags,'-DMESHCORE_LORA_OTA_COMPANION=1','-I'+str(c),'-I'+str(b),str(pathlib.Path(__file__).with_name('native.cpp')),str(c/'Sessions.cpp'),str(s/'Protocol.cpp'),str(s/'Sha256.cpp'),str(tmp/'receiver.o'),str(tmp/'sha.o'),'-o',str(tmp/'test')],check=True)
 subprocess.run([str(tmp/'test')],check=True)
