#!/usr/bin/env python3
import importlib.util
import pathlib
import socket
import struct
import threading
import unittest
p=pathlib.Path(__file__).resolve().parents[2]/'tools/e290_ota_cli.py'
s=importlib.util.spec_from_file_location('cli',p);cli=importlib.util.module_from_spec(s);s.loader.exec_module(cli)
class TestCLI(unittest.TestCase):
 def exercise(self,response,command='ota status'):
  a,b=socket.socketpair();received=[]
  def server():
   try:
    h=b.recv(3);n=struct.unpack('<H',h[1:])[0];data=b''
    while len(data)<n:data+=b.recv(n-len(data))
    received.append(h[:1]+data)
    for byte in response:b.sendall(bytes([byte]))
   except BrokenPipeError:pass
   finally:b.close()
  t=threading.Thread(target=server);t.start()
  try:return cli.exchange(a,command,1),received
  finally:a.close();t.join()
 def test_fragmented_reply_and_async_push(self):
  result,received=self.exercise(b'>\x01\x00\x80'+b'>\x06\x00\x1dready')
  self.assertEqual(result,'ready');self.assertEqual(received,[b'<\x42ota status'])
 def test_error(self):
  with self.assertRaises(RuntimeError):self.exercise(b'>\x02\x00\x01\x03')
 def test_invalid_header(self):
  with self.assertRaises(ValueError):self.exercise(b'<\x01\x00\x00')
 def test_disconnect(self):
  with self.assertRaises(ConnectionError):self.exercise(b'>\x05\x00\x1d')
 def test_invalid_command(self):
  for command in ['x'*160,'ota\x00status']:
   with self.assertRaises(ValueError):cli.exchange(None,command)
if __name__=='__main__':unittest.main(verbosity=2)
