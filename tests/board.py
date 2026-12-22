#!/usr/bin/env python3
"""Exercise only the RAM package over a dedicated WAN link and serial console."""

import argparse
from contextlib import contextmanager
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
from ipaddress import IPv4Address, IPv4Interface
from pathlib import Path
import re
import socket
import subprocess
import sys
import tarfile
import tempfile
import threading
import time

import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import release

PACKAGE = Path("build/onie-installer-arm64-bananapi_bpi_r3-r0.ram-test")
PROMPT = b"ONIE-RECOVERY:/ # "
FILES = ["bin/busybox", "bin/sh", "lib/libc.so", "lib/ld-musl-aarch64.so.1",
         "lib/libgcc_s.so.1", "lib/libubox.so.20260213", "lib/libuci.so.20250120",
         "sbin/uci", "etc/openwrt_release"]


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def command(port, line, timeout=20):
    if line is not None:
        port.write(line.encode("ascii") + b"\r")
    deadline = time.monotonic() + timeout
    buf = b""
    while time.monotonic() < deadline:
        buf += port.read(min(4096, max(1, port.in_waiting)))
        if buf.endswith(PROMPT):
            # BusyBox ash wraps echoed commands on a narrow serial console.
            reply = buf.replace(b"\r\r\n", b"").replace(b"\r", b"")
            return reply.partition(b"\n")[2][:-len(PROMPT)].decode(errors="replace")
        require(len(buf) < 65536, "excessive console output")
    raise RuntimeError("console timeout " + repr(buf[-300:]))


@contextmanager
def http(host, peer, blobs):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.client_address[0] != peer or self.path not in blobs:
                self.send_error(403)
                return
            data = blobs[self.path]
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    with HTTPServer((host, 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield "http://%s:%d" % server.server_address
        finally:
            server.shutdown()
            thread.join()


def download(port, url, name, data, dest):
    digest = hashlib.sha256(data).hexdigest()
    out = command(port, f"timeout -t 25 wget -Y off -q -O {dest} {url}/{name} && "
                        f"sha256sum {dest}", 30)
    require(digest + "  " + dest in out, "transfer mismatch " + out)
    print("PASS SHA-256", name, digest)


def readback(port, host, peer, slot, length):
    with socket.socket() as listener:
        listener.bind((host, 0))
        listener.listen(1)
        listener.settimeout(12)
        line = (f"head -c {length} {slot} | timeout -t 18 nc {host} "
                f"{listener.getsockname()[1]}")
        port.write(line.encode("ascii") + b"\r")
        stream, addr = listener.accept()
        with stream:
            require(addr[0] == peer, "unexpected sender")
            stream.settimeout(12)
            data = stream.makefile("rb").read(length)
        command(port, None, 22)
        return data


def extract(fit, work):
    pos = subprocess.check_output(["fdtget", "-tu", fit, "/images/rootfs-1",
                                   "data-position"], text=True).strip()
    root = work / "root"
    subprocess.run(["unsquashfs", "-quiet", "-no-progress", "-d", root, "-o",
                    pos, fit, *FILES], check=True)
    archive = work / "userspace.tar"
    with tarfile.open(archive, "w", format=tarfile.GNU_FORMAT) as tar:
        for entry in FILES:
            tar.add(root / entry, arcname=entry, recursive=False)
    return archive.read_bytes()


def exercise(port, host, peer, directory, original):
    package = PACKAGE.read_bytes()
    require(PACKAGE.with_name(PACKAGE.name + ".sha256").read_text().split()[0] ==
            hashlib.sha256(package).hexdigest(), "package digest mismatch")
    require(package.endswith(original), "incorrect installer payload")
    require(b"/usr/sbin/fw_setenv" not in package[:-len(original)] and
            b"RAM-only package" in package[:-len(original)], "wrong build")
    path = directory + "/installer"
    blobs = {"/installer": package}
    with http(host, peer, blobs) as url:
        download(port, url, "installer", package, path)
        out = command(port, f"chmod 700 {path} && {path} --verify")
        require(release.SHA in out, out)
        out = command(port, f"cp {path} {path}.bad && echo x >> {path}.bad && "
                            f"{path}.bad --verify; echo check-rc=$?")
        require("wrong FIT SHA-256" in out and "check-rc=1" in out, out)
        print("PASS corrupted payload rejected")
        # This build always returns failure to the real ONIE installer.
        # Never pass a diagnostic flag to a CLI that reboots on success.
        pre = command(port, "test ! -e /var/tmp/installer && test ! -e /run/install.rc "
                            "&& test ! -e /tmp/.install_url_parms && echo clear")
        require(pre.strip() == "clear", "installer already in use")
        out = command(port, f"onie-nos-install file://{path}; "
                            "echo installer-rc=$(cat /run/install.rc)", 35)
        print(out.strip())
        cleanup = command(port, "if test -e /var/tmp/installer; then rm /var/tmp/installer; fi; "
                                "rm /run/install.rc && test ! -e /var/tmp/installer && echo cleaned")
        require(cleanup.strip() == "cleaned", "check ONIE cleanup " + cleanup)
        require("installer-rc=1" in out and "RAM-only package" in out,
                "ONIE did not confirm the expected refusal")
        print("PASS ONIE refused persistent installation")
        out = command(port, path + " --ram-test", 40)
        print(out.strip())
        match = re.search(r"^RAM_SLOT=(/tmp/openwrt-onie\.[a-zA-Z0-9]{6})/production$",
                          out, re.M)
        require(match and release.SHA in out and "RAM_TEST_OK" in out, out)
        slotdir = match.group(1)
        try:
            data = readback(port, host, peer, slotdir + "/production", len(original))
        finally:
            command(port, f"rm {slotdir}/production && rmdir {slotdir}")
        require(data == original, f"readback mismatch ({len(data)} bytes)")
        print("PASS byte-for-byte readback", len(data))
        with tempfile.TemporaryDirectory() as tmp:
            fit = Path(tmp) / "installed.itb"
            fit.write_bytes(data)
            blobs["/user"] = extract(fit, Path(tmp))
        download(port, url, "user", blobs["/user"], directory + "/user.tar")
        root = directory + "/root"
        out = command(port, f"mkdir {root} && tar -xf {directory}/user.tar -C {root} "
                            f"&& mkdir -p {root}/etc/config {root}/tmp && echo ready")
        require("ready" in out, out)
        out = command(port, f"chroot {root} /bin/sh -c '/bin/busybox cat /etc/openwrt_release && "
                            "echo config system main > /etc/config/system; "
                            "/sbin/uci set system.main.hostname=ramcheck && "
                            "/sbin/uci commit system && /sbin/uci get system.main.hostname'")
        print(out.strip())
        require(release.VERSION in out and "mediatek/filogic" in out and
                "\nramcheck\n" in out, "OpenWrt userspace failed")
        print("PASS installed OpenWrt shell and UCI")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--host", required=True, type=IPv4Address)
    parser.add_argument("--peer", required=True, type=IPv4Interface)
    args = parser.parse_args()
    require(args.host in args.peer.network and args.host != args.peer.ip, "wrong subnet")
    original = (release.ROOT / release.FIT).read_bytes()
    require(hashlib.sha256(original).hexdigest() == release.SHA, "wrong release")
    with serial.Serial(args.serial, 115200, timeout=.08, exclusive=True) as port:
        command(port, "", 4)
        pre = command(port, "onie-sysinfo -p; onie-sysinfo -l; cat /proc/cmdline; "
                            "cat /proc/partitions; ip link show wan; ip -4 addr show dev wan")
        require("arm64-bananapi_bpi_r3-r0" in pre and "u-boot" in pre and
                "boot_reason=rescue" in pre and "mmcblk" not in pre and
                "inet " not in pre and "LOWER_UP" in pre, "unexpected host " + pre)
        check = command(port, "test ! -e /sys/class/mmc_host && test ! -e /proc/mtd "
                              "&& grep -q ' /var/tmp tmpfs ' /proc/mounts "
                              "&& grep -q ' /run tmpfs ' /proc/mounts "
                              "&& grep -q ' /tmp tmpfs ' /proc/mounts && echo safe")
        require(check.strip() == "safe", "not RAM rescue")
        directory = command(port, "mktemp -d /tmp/owcheck.XXXXXX").strip()
        require(re.fullmatch(r"/tmp/owcheck\.[a-zA-Z0-9]{6}", directory), directory)
        added = False
        try:
            out = command(port, f"ip addr add {args.peer} dev wan && echo ready")
            added = out.strip() == "ready"
            require(added, out)
            exercise(port, str(args.host), str(args.peer.ip), directory, original)
        finally:
            if added:
                command(port, f"ip addr del {args.peer} dev wan")
            out = command(port, f"rm -r {directory} && echo cleared; ip -4 addr show dev wan")
            require("cleared" in out and "inet " not in out, "check cleanup " + out)
            print("PASS removed temporary files and IP")


if __name__ == "__main__":
    main()
