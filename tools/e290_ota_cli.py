#!/usr/bin/env python3
"""Send a local CLI command through MeshCore v1.18's existing TCP protocol.
The companion accepts one TCP client; disconnect other clients before use.
"""
import argparse
import socket
import struct
import time

def exchange(sock, command, timeout=10):
    payload=b'\x42'+command.encode('utf-8')
    if len(payload)>160 or '\x00' in command:
        raise ValueError('Command exceeds 159 UTF-8 bytes or contains NUL')
    sock.sendall(b'<'+struct.pack('<H',len(payload))+payload)
    deadline=time.monotonic()+timeout
    def read_exact(n):
        out=bytearray()
        while len(out)<n:
            remaining=deadline-time.monotonic()
            if remaining<=0: raise TimeoutError('No CLI reply')
            sock.settimeout(remaining)
            chunk=sock.recv(n-len(out))
            if not chunk: raise ConnectionError('Companion closed the connection')
            out.extend(chunk)
        return bytes(out)
    while True:
        header=read_exact(3)
        length=struct.unpack('<H',header[1:])[0]
        if header[:1]!=b'>' or not 1<=length<=255:
            raise ValueError('Invalid companion frame')
        frame=read_exact(length)
        if frame[0]==29: return frame[1:].decode('utf-8',errors='replace')
        if frame[0]==1: raise RuntimeError(f'Companion rejected command: {frame.hex()}')
        # Other asynchronous frames can precede the CLI response.

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('host');p.add_argument('command',nargs='+');p.add_argument('--port',type=int,default=5000)
    a=p.parse_args()
    try:
        with socket.create_connection((a.host,a.port),timeout=10) as sock:
            print(exchange(sock,' '.join(a.command)))
    except (OSError,ValueError,RuntimeError) as e: p.exit(1,f'Error: {e}\n')
if __name__=='__main__': main()
