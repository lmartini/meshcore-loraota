#!/usr/bin/env python3
"""Local companion CLI and verified image uploader over local BLE, TCP or USB text."""
import argparse,asyncio,hashlib,re,sys,time
from pathlib import Path
RX='6e400002-b5a3-f393-e0a9-e50e24dcca9e'
TX='6e400003-b5a3-f393-e0a9-e50e24dcca9e'
class USB:
    def __init__(self,port):
        import serial
        self.serial=serial.Serial(port,115200,timeout=0.1)
        self.serial.reset_input_buffer()
    async def command(self,text,timeout=60):
        self.serial.write((text+'\n').encode('ascii'))
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            raw=await asyncio.to_thread(self.serial.readline)
            reply=raw.decode('utf-8',errors='replace').strip()
            if reply.startswith('> '):reply=reply[2:]
            if reply:return reply
        raise TimeoutError('No USB CLI reply')
    async def close(self):self.serial.close()
class BLE:
    async def connect(self,address):
        from bleak import BleakClient
        self.queue=asyncio.Queue()
        self.client=BleakClient(address,pair=True,timeout=90)
        await self.client.connect()
        try:
            self.rx=self.client.services.get_characteristic(RX)
            if not self.rx:raise RuntimeError('Nordic UART RX not found')
            await self.client.start_notify(TX,self.received)
            for _ in range(100):
                if self.rx.max_write_without_response_size>=176:break
                await asyncio.sleep(0.1)
            if self.rx.max_write_without_response_size<176:
                raise RuntimeError('BLE ATT payload <176 bytes. Negotiate a larger MTU or use USB; CLI frames cannot be fragmented.')
        except BaseException:
            await self.client.disconnect();raise
    def received(self,characteristic,data):
        if data and data[0]==29:self.queue.put_nowait(bytes(data[1:]).decode('utf-8',errors='replace').rstrip('\0'))
    async def command(self,text,timeout=60):
        frame=bytes([66])+text.encode('ascii')
        if len(frame)>min(175,self.rx.max_write_without_response_size):raise ValueError('Command exceeds companion frame limit')
        while not self.queue.empty():self.queue.get_nowait()
        await self.client.write_gatt_char(self.rx,frame,response=False)
        return await asyncio.wait_for(self.queue.get(),timeout)
    async def close(self):await self.client.disconnect()
class TCP:
    async def connect(self,host,port):
        self.reader,self.writer=await asyncio.wait_for(asyncio.open_connection(host,port),15)
    async def reply(self):
        while True:
            header=await self.reader.readexactly(3)
            length=int.from_bytes(header[1:],"little")
            if header[0]!=ord(">") or not 1<=length<=256:
                raise ValueError("Invalid companion TCP header")
            data=await self.reader.readexactly(length)
            if data[0]==29:
                return data[1:].decode("utf-8",errors="replace").rstrip(chr(0))
    async def command(self,text,timeout=60):
        frame=bytes([66])+text.encode("ascii")
        if len(frame)>175:raise ValueError("Command exceeds companion frame limit")
        self.writer.write(b"<"+len(frame).to_bytes(2,"little")+frame)
        await self.writer.drain()
        return await asyncio.wait_for(self.reply(),timeout)
    async def close(self):
        self.writer.close()
        await self.writer.wait_closed()

async def put(link,path,name):
    data=path.read_bytes()
    if not re.fullmatch(r'[A-Za-z0-9_][A-Za-z0-9_.-]{0,43}\.bin',name,re.I) or '..' in name:
        raise ValueError('Use a .bin name up to 48 ASCII characters: letters, digits, _, -, .')
    digest=hashlib.sha256(data).hexdigest()
    reply=await link.command(f'ota put begin {name} {len(data)} {digest}')
    match=re.fullmatch(r'OK offset=(\d+)',reply)
    if not match:raise RuntimeError(reply)
    offset=int(match[1])
    if not 0<=offset<=len(data):raise RuntimeError('Invalid upload offset')
    while offset<len(data):
        block=data[offset:offset+64];expected=f'OK offset={offset+len(block)}'
        for attempt in range(3):
            try:reply=await link.command(f'ota put data {offset} {block.hex()}',timeout=15)
            except (TimeoutError,asyncio.TimeoutError):
                if attempt==2:raise
                continue
            if reply==expected:break
            if reply.startswith('ERR'):raise RuntimeError(reply)
        else:raise RuntimeError('No matching chunk acknowledgement')
        offset+=len(block)
        print(f'\rStored {offset}/{len(data)} bytes ({offset*100//len(data)}%)',end='',flush=True)
    print()
    try:reply=await link.command('ota put end',timeout=120)
    except (TimeoutError,asyncio.TimeoutError):reply='No final reply; checking stored image'
    check=await link.command(f'ota image {name}',timeout=120)
    if f'sha256={digest}' not in check or f'size={len(data)} ' not in check:
        raise RuntimeError(f'{reply}; image verification failed: {check}')
    print('Verified on device:',name)
async def run(args):
    link=USB(args.port) if args.port else TCP() if args.tcp else BLE()
    if args.tcp:await link.connect(args.tcp,args.tcp_port)
    if args.ble:await link.connect(args.ble)
    try:
        if args.upload:await put(link,Path(args.upload),args.name or Path(args.upload).name)
        elif args.command:print(await link.command(args.command))
        else:
            while True:
                try:text=await asyncio.to_thread(input,'companion> ')
                except EOFError:break
                if text in ('quit','exit'):break
                if text.strip():print(await link.command(text))
    finally:await link.close()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    g=p.add_mutually_exclusive_group(required=True);g.add_argument('--port');g.add_argument('--ble')
    g.add_argument('--tcp',metavar='HOST',help='Companion IP on a trusted LAN')
    p.add_argument('--tcp-port',type=int,default=5000)
    g=p.add_mutually_exclusive_group();g.add_argument('--upload');g.add_argument('--command')
    p.add_argument('--name',help='destination filename for --upload')
    try:asyncio.run(run(p.parse_args()))
    except (Exception,KeyboardInterrupt) as error:print(f'Error: {error}',file=sys.stderr);return 1
    return 0
if __name__=='__main__':sys.exit(main())
