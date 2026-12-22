import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from package import package


def invoke(exe, *args, expect, **kw):
    result = subprocess.run([exe, *args], capture_output=True, timeout=12, **kw)
    if (result.returncode == 0) != expect:
        raise RuntimeError(result)


with tempfile.TemporaryDirectory(dir="build") as directory:
    exe = Path(directory) / "install"
    package(Path("build/native"), exe)
    invoke(exe, "--verify", expect=True)
    invoke(exe, "--verify", expect=False, env=dict(os.environ, onie_exec_url="file"))
    invoke(exe, "--device", "/dev/null", expect=False)
    original = exe.read_bytes()
    for data in (original[:-64], original+b"x", original[:-1]+bytes([original[-1]^1])):
        exe.write_bytes(data)
        invoke(exe, "--verify", expect=False)
    print("PASS package, diagnostic guard, invalid arguments and damaged FITs")
