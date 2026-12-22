#!/usr/bin/env python3
"""Fetch and verify the pinned BPI-R3 OpenWrt release before packaging."""

import gzip
import hashlib
import pathlib
import shutil
import subprocess
import tempfile

VERSION = "25.12.7"
NAME = f"openwrt-{VERSION}-mediatek-filogic-bananapi_bpi-r3-squashfs-sysupgrade.itb"
BASE = f"https://downloads.openwrt.org/releases/{VERSION}/targets/mediatek/filogic"
KEY = "https://raw.githubusercontent.com/openwrt/keyring/master/gpg/0x1D53D1877742E911.asc"
PRIMARY = "8A8BC12F46B836C0F9CDB36F1D53D1877742E911"
SIGNER = "92C561DE55AE6552F3C736B82B0151090606D1D9"
DISK = f"openwrt-{VERSION}-mediatek-filogic-bananapi_bpi-r3-sdcard.img.gz"
DISK_SHA = "e20b350d7236fdd072cf07696f5a045033aef01bedcad5bc4e3aec6870cd2500"
START = 131072
FIT = "production.itb"
SHA = "6b65a315038c5645126473dc0e19d86cf94f4bdd8ee92c8eb4e2f0ac20c44eed"
UPGRADE_SHA = "3b4c56509d48b8866507fc2fe939065027b13ef3cac937a6669689fd86bb59f8"
ROOT = pathlib.Path("build")
CONFIG = "config-mt7986a-bananapi-bpi-r3"
SD = "mt7986a-bananapi-bpi-r3-sd"


def fetch(name, url):
    dest = ROOT / name
    if not dest.exists():
        with tempfile.NamedTemporaryFile(dir=ROOT) as part:
            subprocess.run(["curl", "-fsSL", "--proto", "=https", "--retry", "2",
                            "--max-time", "180", url], stdout=part, check=True)
            part.flush()
            shutil.copyfile(part.name, dest)
    return dest


def check(condition, reason):
    if not condition:
        raise ValueError(reason)


def verify():
    ROOT.mkdir(exist_ok=True)
    key = fetch("release.asc", KEY)
    sums = fetch("sha256sums", BASE + "/sha256sums")
    sig = fetch("sha256sums.asc", BASE + "/sha256sums.asc")
    with tempfile.TemporaryDirectory() as home:
        ring = pathlib.Path(home) / "keys.gpg"
        subprocess.run(["gpg", "--batch", "--homedir", home, "--dearmor", "-o",
                        ring, key], check=True)
        report = subprocess.check_output(
            ["gpgv", "--homedir", home, "--keyring", ring, "--status-fd", "1",
             sig, sums], text=True)
        valid = [line.split() for line in report.splitlines()
                 if line.startswith("[GNUPG:] VALIDSIG ")]
        check(len(valid) == 1 and valid[0][2] == SIGNER and valid[0][-1] == PRIMARY,
              "unexpected release signer")
    check(sums.read_text().splitlines().count(f"{UPGRADE_SHA} *{NAME}") == 1,
          "release pin missing from signed checksums")
    check(sums.read_text().splitlines().count(f"{DISK_SHA} *{DISK}") == 1,
          "card image pin missing from signed checksums")
    image = fetch(DISK, BASE + "/" + DISK)
    check(hashlib.sha256(image.read_bytes()).hexdigest() == DISK_SHA, "wrong card image")
    upgrade = fetch(NAME, BASE + "/" + NAME).read_bytes()
    check(hashlib.sha256(upgrade).hexdigest() == UPGRADE_SHA, "wrong sysupgrade image")
    # This pinned factory image ends with the production FIT. Keep fwtool
    # metadata from the upgrade download out of the blank overlay area.
    with gzip.open(image) as src:
        src.seek(START * 512)
        data = src.read(len(upgrade) + 1)
    check(hashlib.sha256(data).hexdigest() == SHA and upgrade.startswith(data),
          "factory FIT differs from release pin or sysupgrade prefix")
    fit = ROOT / FIT
    fit.write_bytes(data)

    def prop(node, key, fmt="s"):
        return subprocess.check_output(["fdtget", "-t", fmt, fit, node, key],
                                       text=True).strip()

    check(prop("/configurations", "default") == CONFIG, "wrong board")
    check(prop("/configurations/" + CONFIG, "loadables") == "rootfs-1",
          "not a production FIT")
    check(prop("/configurations/" + SD, "fdt") == "fdt-" + SD, "no SD overlay")
    root = "/images/rootfs-1"
    offset = int(prop(root, "data-position", "u"))
    size = int(prop(root, "data-size", "u"))
    check(data[offset:offset+4] == b"hsqs" and offset + size <= len(data),
          "invalid external SquashFS")
    (ROOT / "release.h").write_text(
        f'#define VERSION "{VERSION}"\n#define DIGEST "{SHA}"\n'
        f'#define FIT_SIZE {len(data)}u\n#define CONFIG "{CONFIG}"\n'
        f'#define SD_OVERLAY "{SD}"\n')
    print(f"Verified {DISK} production FIT, {len(data)} bytes, rootfs offset {offset}")
    return fit


if __name__ == "__main__":
    verify()
