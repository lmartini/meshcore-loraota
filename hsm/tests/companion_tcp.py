"""Exercise local TCP command framing, upload offsets and SHA-256 readback."""
import asyncio
import contextlib
import hashlib
import io
import sys
import tempfile
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/"tools"))
from ota_companion_cli import TCP, put

async def test():
    content=bytes(range(251))*3
    data=bytearray()
    digest=hashlib.sha256(content).hexdigest()

    async def companion(reader,writer):
        try:
            while True:
                header=await reader.readexactly(3)
                assert header[0]==ord("<")
                frame=await reader.readexactly(int.from_bytes(header[1:],"little"))
                assert frame[0]==66 and len(frame)<=175
                cmd=frame[1:].decode("ascii")
                if cmd.startswith("ota put begin "):
                    assert cmd==f"ota put begin test.bin {len(content)} {digest}"
                    answer="OK offset=0"
                elif cmd.startswith("ota put data "):
                    _,_,_,offset,block=cmd.split()
                    assert int(offset)==len(data)
                    data.extend(bytes.fromhex(block))
                    answer=f"OK offset={len(data)}"
                elif cmd=="ota put end":
                    assert data==content
                    answer="OK image verified and stored"
                else:
                    assert cmd=="ota image test.bin"
                    answer=f"size={len(data)} board=2900 sha256={hashlib.sha256(data).hexdigest()}"
                reply=bytes([29])+answer.encode("ascii")
                # A non-CLI notification precedes a split reply.
                writer.write(b">\x01\x00\x80>")
                await writer.drain()
                writer.write(len(reply).to_bytes(2,"little")+reply)
                await writer.drain()
        except asyncio.IncompleteReadError:
            pass
        finally:
            writer.close()

    server=await asyncio.start_server(companion,"127.0.0.1",0)
    async with server:
        client=TCP()
        await client.connect(*server.sockets[0].getsockname())
        with tempfile.TemporaryDirectory() as folder:
            f=Path(folder)/"test.bin"
            f.write_bytes(content)
            with contextlib.redirect_stdout(io.StringIO()):
                await asyncio.wait_for(put(client,f,f.name),5)
            assert data==content
        await client.close()

asyncio.run(test())
print("PASS companion TCP framing, notifications and upload verification")
