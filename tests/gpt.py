"""Test the release GPT in a temporary regular file, never on a block device."""

import ctypes
import gzip
from pathlib import Path
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import release


class Slot(ctypes.Structure):
    _fields_ = [("cid", ctypes.c_char * 33), ("part", ctypes.c_uint),
                ("start", ctypes.c_ulonglong), ("sectors", ctypes.c_ulonglong)]


def run():
    image = release.ROOT / release.DISK
    with gzip.open(image) as stream:
        original = stream.read(34 * 512)
        stream.seek(release.START * 512)
        release.check(stream.read() == (release.ROOT / release.FIT).read_bytes(),
                      "production slot differs from packaged bytes")
    check = ctypes.CDLL("build/gpt-test.so").check_gpt
    check.argtypes = [ctypes.c_int, ctypes.POINTER(Slot)]
    check.restype = ctypes.c_bool
    expected = Slot(b"", 7, 131072, 917504)

    def trial(data, accept=False, slot=expected):
        with tempfile.TemporaryFile() as fp:
            fp.write(data)
            fp.flush()
            release.check(check(fp.fileno(), ctypes.byref(slot)) == accept, "GPT result")

    trial(original, True)
    trial(original[:1024])
    trial(original, slot=Slot(b"", 6, 131072, 917504))
    trial(original, slot=Slot(b"", 7, 131072, 917503))
    trial(original, slot=Slot(b"", 7, 133120, 917504))
    # Recompute both CRCs to exercise semantic checks independently.
    for offset in (1792, 1792 + 56, 1792 + 48, 1664 + 40, 1792 + 32):
        changed = bytearray(original)
        if offset == 1664 + 40:
            struct.pack_into("<Q", changed, offset, 131072)  # overlaps by one sector
        else:
            changed[offset] ^= 1
        trial(changed)
        struct.pack_into("<I", changed, 600, zlib.crc32(changed[1024:]))
        struct.pack_into("<I", changed, 528, 0)
        struct.pack_into("<I", changed, 528, zlib.crc32(changed[512:604]))
        trial(changed)
    print("PASS OpenWrt SD GPT, invalid CRCs, wrong type, label, flags, geometry and overlap")


if __name__ == "__main__":
    run()
