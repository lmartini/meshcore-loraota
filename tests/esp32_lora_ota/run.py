#!/usr/bin/env python3
"""Native tests use the real sender and ESP32 receiver protocol state machines."""
import pathlib,subprocess,tempfile
root=pathlib.Path(__file__).resolve().parents[2]
s=root/'examples/simple_sensor/lora_sender'
c=root/'examples/companion_radio/lora_ota'
r=root/'src/helpers/esp32/lora_ota'
with tempfile.TemporaryDirectory() as tmp:
    flags=['-std=c++11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-g','-O1']
    for p in (r/'Receiver.cpp',r.parent/'LoraOTA.cpp'):
        out=str(pathlib.Path(tmp)/p.with_suffix('.o').name)
        subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-c',str(p),'-o',out],check=True)
        assert not subprocess.check_output(['nm','--defined-only',out],text=True).strip()
    for board,drive,defines in [(4001,22,['-DLOTA_S3_PROFILE=Profile_Heltec_v3','-DLORA_TX_POWER=22']),
                                (4007,22,['-DLOTA_S3_PROFILE=Profile_RAK_3112','-DRAK_3112=1','-DLORA_TX_POWER=22']),
                                (4010,9,['-DLOTA_S3_PROFILE=Profile_heltec_tracker_v2','-DLORA_TX_POWER=9']),
                                (4011,10,['-DLOTA_S3_PROFILE=Profile_heltec_v4','-DLORA_TX_POWER=10','-DTEST_16MB']),
                                (4017,8,['-DLOTA_S3_PROFILE=Profile_LilyGo_TETH_Elite_sx1262','-DLORA_TX_POWER=8','-DTEST_16MB']),
                                (3233,22,['-DSEEED_XIAO_S3=1']),
                                (2900,22,['-DE290_REPEATER=1','-DVision_Master_E290']),
                                (2902,8,['-DE290_REPEATER=1','-DVision_Master_E290','-DHELTEC_E290_2W'])]:
        target=[*flags,*defines,f'-DTEST_BOARD={board}',f'-DTEST_DRIVE={drive}','-no-pie']
        out=str(pathlib.Path(tmp)/'native')
        subprocess.run(['g++',*target,'-DMESHCORE_ESP32_LORA_OTA=1','-DMESHCORE_LORA_OTA_COMPANION=1',
            '-I'+str(root/'src'),'-I'+str(s),'-I'+str(c),str(s/'Protocol.cpp'),str(s/'Sha256.cpp'),
            str(c/'Sessions.cpp'),str(r/'Receiver.cpp'),str(pathlib.Path(__file__).with_name('native.cpp')),'-o',out],check=True)
        subprocess.run([out],check=True)

        adapter=str(pathlib.Path(tmp)/'adapter')
        subprocess.run(['g++',*target,'-DMESHCORE_ESP32_LORA_OTA=1','-DESP32=1',
            '-I'+str(root/'tests/esp32_lora_ota/stubs'),'-I'+str(root/'src'),
            str(s/'Protocol.cpp'),str(s/'Sha256.cpp'),str(r/'Receiver.cpp'),
            str(root/'tests/esp32_lora_ota/adapter.cpp'),'-o',adapter],check=True)
        subprocess.run([adapter],check=True)

# Check that the host preparation tool agrees with firmware image validation.
import importlib.util,struct,hashlib
spec=importlib.util.spec_from_file_location('prepare',root/'tools/prepare_lora_sender.py')
prepare=importlib.util.module_from_spec(spec);spec.loader.exec_module(prepare)
image=bytearray(1048576)
image[0]=0xe9;image[1]=3;image[12]=9
struct.pack_into('<I',image,32,0xabcd5432)
assert len(prepare.ESP32_BOARDS)==21
for board in prepare.ESP32_BOARDS:
    struct.pack_into('<16sIIII',image,1016,b'MeshCoreLoRaOTA1',1,board,0x10000,0)
    assert prepare.validate(image)==(board,hashlib.sha256(image).hexdigest())
struct.pack_into('<16sIIII',image,1016,b'MeshCoreLoRaOTA1',1,4099,0x10000,0)
try: prepare.validate(image)
except ValueError: pass
else: raise AssertionError('unknown S3 board accepted')
struct.pack_into('<16sIIII',image,1016,b'MeshCoreLoRaOTA1',1,4001,0x10000,0)
image[12]=0
try: prepare.validate(image)
except ValueError: pass
else: raise AssertionError('non-S3 image accepted')
print('PASS: Python preparation helper recognizes S3 and rejects the wrong MCU')
