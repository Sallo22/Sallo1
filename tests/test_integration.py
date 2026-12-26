import sys
from pathlib import Path
import struct
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from integrate_app import add_library, header


def sample(encrypted=False,padding=True):
    data=bytearray(4096)
    count,total=1,152
    struct.pack_into('<8I',data,0,0xFEEDFACF,0x100000C,0,2,count,total,0,0)
    struct.pack_into('<II16s4Q4I',data,32,0x19,152,b'__TEXT',0,4096,0,4096,7,5,1,0)
    struct.pack_into('<16s16sQQ8I',data,104,b'__text',b'__TEXT',1024,64,1024,2,0,0,0,0,0,0)
    data[1024:1088]=b'X'*64
    if encrypted:
        struct.pack_into('<II',data,16,2,total+24)
        struct.pack_into('<6I',data,184,0x2C,24,1024,64,1,0)
    if not padding:
        data[184:1024]=b'Y'*(1024-184)
    return bytes(data)


class IntegrationTests(unittest.TestCase):
    def test_patch_preserves_code_and_input(self):
        original=sample()
        result,changes=add_library(original)
        self.assertEqual(original,sample())
        self.assertEqual(result[1024:],original[1024:])
        self.assertEqual(header(result)[0],2)
        self.assertEqual(len(result),len(original))
        for change in changes:
            o=change['file_offset'];before=bytes.fromhex(change['original_hex']);after=bytes.fromhex(change['replacement_hex'])
            self.assertEqual(original[o:o+len(before)],before)
            self.assertEqual(result[o:o+len(after)],after)
        restored=bytearray(result)
        for change in changes:
            before=bytes.fromhex(change['original_hex']);o=change['file_offset']
            restored[o:o+len(before)]=before
        self.assertEqual(bytes(restored),original)

    def test_reject_duplicate(self):
        result,_=add_library(sample())
        with self.assertRaisesRegex(ValueError,'already loads'):
            add_library(result)

    def test_reject_encrypted_input(self):
        with self.assertRaisesRegex(ValueError,'Encrypted code'):
            add_library(sample(encrypted=True))

    def test_reject_insufficient_padding(self):
        with self.assertRaisesRegex(ValueError,'padding'):
            add_library(sample(padding=False))

    def test_reject_wrong_architecture(self):
        data=bytearray(sample());struct.pack_into('<I',data,4,0x1000007)
        with self.assertRaisesRegex(ValueError,'ARM64'):
            add_library(bytes(data))


if __name__=='__main__':
    unittest.main()
