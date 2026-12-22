#!/usr/bin/env python3
"""Attach the official, unmodified FIT to the installer executable."""

import hashlib
from pathlib import Path
import sys
import release


def package(stub, dest):
    payload = (release.ROOT / release.FIT).read_bytes()
    release.check(hashlib.sha256(payload).hexdigest() == release.SHA, "unexpected FIT")
    exe = stub.read_bytes()
    data = exe + payload
    release.check(b"ONIE-UPDATER-COOKIE" not in b"\n".join(data.split(b"\n", 100)[:100]),
                  "ONIE would classify this as an updater")
    dest.write_bytes(data)
    dest.chmod(0o755)
    digest = hashlib.sha256(data).hexdigest()
    dest.with_name(dest.name + ".sha256").write_text(f"{digest}  {dest.name}\n")
    print(digest, dest)


if __name__ == "__main__":
    package(Path(sys.argv[1]), Path(sys.argv[2]))
