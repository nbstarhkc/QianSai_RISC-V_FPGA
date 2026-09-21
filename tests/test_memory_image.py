"""Executable image validation, including images larger than OCR and corruption."""
import struct
import sys
import unittest
import zlib
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'scripts'))
from flash_image import validate_app
from build_firmware import APP_BASE, APP_ABI

def image(payload, abi=APP_ABI):
    h=struct.pack('<7I',0x31505041,abi,APP_BASE,APP_BASE,len(payload),zlib.crc32(payload),0)
    return h+struct.pack('<I',zlib.crc32(h))+payload

class Images(unittest.TestCase):
    def test_old_64k_layout_rejected(self):
        with self.assertRaises(ValueError):validate_app(image(b'old layout',abi=1))
    def test_large_application(self):validate_app(image(bytes(range(256))*1024))
    def test_corruption(self):
        valid=image(bytes(range(256))*1024)
        for at in [0,8,12,16,20,28,32,len(valid)-1]:
            with self.subTest(at=at):
                broken=bytearray(valid);broken[at]^=0x80
                with self.assertRaises(ValueError):validate_app(bytes(broken))
    def test_truncated_and_empty(self):
        for bad in [b'',image(b''),image(b'abc')[:-1]]:
            with self.assertRaises(ValueError):validate_app(bad)
if __name__=='__main__':unittest.main()
