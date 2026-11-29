"""Offline whole-image reference for the mkmodel host tool; pass its executable."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


def image(objects, corrupt=-1, header_fault=False):
    sectors = (len(objects)*128 + 511)//512
    first = 1 + sectors
    table, payload = bytearray(512*sectors), bytearray()
    for i, (name, kind, data) in enumerate(objects):
        span = (len(data) + 511)//512
        entry = struct.pack("<32sQQQII32s32x", name.encode(), len(data), first, span,
                            kind, 0, hashlib.sha256(data).digest())
        table[i*128:(i+1)*128] = entry
        body = bytearray(data.ljust(span*512, b"\0"))
        if i == corrupt:
            body[len(data)//2] ^= 1
        payload.extend(body)
        first += span
    header = bytearray(512)
    struct.pack_into("<8sIIQIII", header, 0, b"AURMODEL", 1, 512, max(2,first),
                     len(objects), 1, sectors)
    header[64:96] = hashlib.sha256(table[:128*len(objects)]).digest()
    header[96:128] = hashlib.sha256(header[:96]).digest()
    if header_fault:
        header[100] ^= 1
    return (header + table + payload).ljust(1024, b"\0")


class TestMkmodel(unittest.TestCase):
    def test_reference_replace_and_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dst = root/"model.img"
            objects = [("small", 0, b"x"), ("aligned", 3, b"r"*512),
                       ("multichunk", 19, bytes(range(256))*577 + b"!")]
            # Force the directory into a second sector as well.
            objects.extend((f"extra{i}", i, bytes([i])) for i in range(4))
            specs = []
            for name, kind, data in objects:
                (root/name).write_bytes(data)
                specs.append(f"{name}:0x{kind:x}={root/name}")
            dst.write_bytes(b"previous content")
            os.chmod(dst, 0o640)
            for flags, corrupt, header_fault in [
                    ([], -1, False), (["--corrupt-header"], -1, True),
                    (["--corrupt-object", "2", "--corrupt-header"], 2, True)]:
                subprocess.run([EXE,*flags,dst,*specs], check=True, capture_output=True)
                self.assertEqual(dst.read_bytes(), image(objects, corrupt, header_fault))
                self.assertEqual(dst.stat().st_mode & 0o777, 0o640)
            before = dst.read_bytes()
            for bad_specs in [[*specs,"missing=absent"], [*specs,specs[0]]]:
                rc = subprocess.run([EXE,dst,*bad_specs], capture_output=True)
                self.assertNotEqual(rc.returncode, 0)
                self.assertEqual(dst.read_bytes(), before)
                self.assertFalse(list(root.glob(".mkmodel.*")))
            subprocess.run([EXE,dst], check=True, capture_output=True)
            self.assertEqual(dst.read_bytes(), image([]))


if __name__ == "__main__":
    EXE = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
