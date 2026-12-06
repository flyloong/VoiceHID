import unittest,zlib
from unittest.mock import patch
import profiles
def frame(body):return b'@'+body+b'*'+f'{zlib.crc32(body):08x}'.encode()+b'\r\n'
class FakeSerial:
    def __init__(self,**kw):self.kw=kw;self.data=bytearray();self.written=None;self.dtr=self.rts=True;self.closed=False
    def __enter__(self):return self
    def __exit__(self,*a):self.closed=True
    def reset_input_buffer(self):pass
    def write(self,data):
        self.written=data
        ident=1 if data==b'?' else data[0]-ord('2')
        # Ignore a corrupt acknowledgement before accepting the intact one.
        self.data.extend(b'@1,PROFILE,0,FAST*00000000\n')
        self.data.extend(frame(f'2,PROFILE,{ident},{profiles.NAMES[ident]},confirm_ms=10'.encode()))
    def flush(self):pass
    @property
    def in_waiting(self):return len(self.data)
    def read(self,n):result=bytes(self.data[:n]);del self.data[:n];return result
class ProfilesTest(unittest.TestCase):
    def test_all_modes_and_read_require_crc_ack(self):
        for mode in [None,0,1,2,3]:
            fake=FakeSerial()
            with patch.object(profiles.serial,'Serial',return_value=fake):result=profiles.transact('COM6',mode)
            self.assertEqual(result['id'],1 if mode is None else mode)
            self.assertEqual(fake.written,b'?' if mode is None else bytes([50+mode]))
            self.assertFalse(fake.dtr);self.assertFalse(fake.rts);self.assertTrue(fake.closed)
    def test_invalid_commands_never_open_serial(self):
        with patch.object(profiles.serial,'Serial') as serial:
            for port,mode in [('COM6',4),('COM6',True),('COM6','0'),('../x',0),('COM0',0)]:
                with self.assertRaises(ValueError):profiles.transact(port,mode)
            serial.assert_not_called()
    def test_busy_lock(self):
        profiles.LOCK.acquire()
        try:
            with self.assertRaises(ValueError):profiles.transact('COM6',0)
        finally:profiles.LOCK.release()
if __name__=='__main__':unittest.main()
