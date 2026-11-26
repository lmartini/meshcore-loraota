#!/usr/bin/env python3
"""Run portable sender tests; optionally test against the paired bootloader receiver."""
import argparse
import pathlib
import subprocess
import tempfile
root=pathlib.Path(__file__).resolve().parents[2]
source=root/'examples/simple_sensor/lora_sender'
parser=argparse.ArgumentParser()
parser.add_argument('--bootloader',type=pathlib.Path,help='paired patched bootloader repository')
args=parser.parse_args()
flags=['-DMESHCORE_LORA_OTA_SENDER=1','-std=c++11','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all','-g']
with tempfile.TemporaryDirectory() as temp:
    temp=pathlib.Path(temp)
    # Stock sensor source filters recurse into this directory. Without the
    # dedicated flag, every translation unit must be empty and need no ESP SDK.
    for cpp in source.glob('*.cpp'):
        obj=temp/(cpp.stem+'-disabled.o')
        subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-c',str(cpp),'-o',str(obj)],check=True)
        assert not subprocess.check_output(['nm','--defined-only',str(obj)],text=True).strip(), cpp
    print('PASS: dedicated sender sources are empty without the build flag',flush=True)
    common=[str(source/'Protocol.cpp'),str(source/'Sha256.cpp'),'-I'+str(source)]
    subprocess.run(['g++',*flags,*common,str(root/'tests/lora_sender/unit.cpp'),'-o',str(temp/'unit')],check=True)
    subprocess.run([str(temp/'unit')],check=True)
    if args.bootloader:
        boot=args.bootloader.resolve()/'src/lora_ota'
        includes=['-I'+str(boot),'-I'+str(boot/'vendor/sha256')]
        objects=[]
        for name,path in [('receiver',boot/'receiver.c'),('sha',boot/'vendor/sha256/sha256.c')]:
            obj=temp/(name+'.o');objects.append(str(obj))
            subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',*includes,'-c',str(path),'-o',str(obj)],check=True)
        subprocess.run(['g++',*flags,*common,*includes,str(root/'tests/lora_sender/interop.cpp'),*objects,'-o',str(temp/'interop')],check=True)
        subprocess.run([str(temp/'interop')],check=True)
    import ctypes, hashlib, hmac, random, struct, importlib.util
    shared=temp/'oracle.so'
    subprocess.run(['g++',*flags,'-shared','-fPIC',*common,str(root/'tests/lora_sender/oracle.cpp'),'-o',str(shared)],check=True)
    oracle=ctypes.CDLL(str(shared))
    oracle.oracle_frame.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_void_p]
    oracle.oracle_frame.restype=ctypes.c_size_t
    oracle.oracle_image.argtypes=[ctypes.c_void_p,ctypes.c_uint32,ctypes.c_void_p]
    oracle.oracle_image.restype=ctypes.c_bool
    rng=random.Random(4231)
    for _ in range(2000):
        data=rng.randbytes(rng.randrange(225)); key=rng.randbytes(16); out=ctypes.create_string_buffer(252)
        n=oracle.oracle_frame(data,len(data),key,out)
        body=struct.pack('<2sBBII',b'LO',1,2,0x12345678,0xabcdef00)+data
        assert out.raw[:n]==body+hmac.digest(key,body,'sha256')[:16]
    image=bytearray(rng.randbytes(712704))
    struct.pack_into('<II',image,0,0x2003ff80,0x26041)
    struct.pack_into('<16sIIII',image,1016,b'MeshCoreLoRaOTA1',1,3401,0x26000,0)
    digest=ctypes.create_string_buffer(32)
    assert oracle.oracle_image(bytes(image),len(image),digest)
    assert digest.raw==hashlib.sha256(image).digest()
    spec=importlib.util.spec_from_file_location('prepare',root/'tools/prepare_lora_sender.py')
    helper=importlib.util.module_from_spec(spec);spec.loader.exec_module(helper)
    assert helper.validate(image)==(3401,hashlib.sha256(image).hexdigest())
    assert helper.session_line('OK loraota 912.000000 600s; starts in 10s; key=00112233445566778899aabbccddeeff')=='session 912.000000 00112233445566778899aabbccddeeff\n'
    for bad in ['session 929 00112233445566778899aabbccddeeff','session 912 00000000000000000000000000000000']:
        try: helper.session_line(bad)
        except ValueError: pass
        else: raise AssertionError('Invalid session accepted')
    print('PASS: 2,000 Python HMAC frame oracles, maximum-image hashlib oracle, preparation helper')
