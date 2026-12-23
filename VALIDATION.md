# Banana Pi BPI-R3 validation

## Original RAM-only test, 2026-12-22

Tested installer source 0820684 with board harness 6d0200d. The hardware run
used a Banana Pi BPI-R3 in ONIE r3-922c46d54ae6 RAM rescue with U-Boot,
USB serial and a dedicated WAN link. The rescue kernel exposed no MMC or
MTD access. The installer payload was OpenWrt 25.12.7 r33553-be3d18fc70,
mediatek/filogic, aarch64_cortex-a53.

| Scope | Observed result |
| --- | --- |
| Host build | Both static AArch64 packages built. Signed release manifest, factory SD and sysupgrade image checks passed. |
| Host storage | The official GPT passed. Wrong geometry, truncation, invalid checksums, type, name, attributes and a one-sector overlap were rejected. |
| Host package and writer | Invalid profiles, argument handling, diagnostic guard, modified FITs, blank slot, stale tail, boundaries, readback, overwrite refusal and boot arguments passed. |
| Host diagnostics | AddressSanitizer and UBSan passed on the slot tests. Cppcheck reported no findings in the enabled warning, performance and portability checks. |
| Physical ONIE | The correct wrapper hash was confirmed over serial. A corrupted copy was rejected. Real onie-nos-install invoked the RAM package and got the expected refusal with status 1. |
| Physical RAM write | Direct --ram-test wrote 12,320,772 bytes to a fresh 64 MiB tmpfs slot. Local readback and an independent full comparison on the laptop passed. |
| Physical userspace | The Pi ran OpenWrt BusyBox ash and UCI from the recovered FIT in a chroot. Setting, committing and reading the test hostname returned ramcheck. |
| Restoration | Temporary files and address removed. WAN and eth0 down with no addresses. Fan control remained at state 2. No restart, SD access or U-Boot environment changes. |

Earlier trials exposed a link preflight issue, missing cat in the minimal chroot,
and cleanup that assumed ONIE retained a temporary file. The final run passed
after correcting the harness. The earlier sysupgrade payload included 541 bytes
of metadata. Results above refer to the final factory-image run only.

## Final artifact SHA-256

```text
6b65a315038c5645126473dc0e19d86cf94f4bdd8ee92c8eb4e2f0ac20c44eed  production.itb
2d73d48abd20a0e64c9fdfb91eac16119368b7d1242bbd320481da8d69df1d4c  onie-installer-arm64-bananapi_bpi_r3-r0.ram-test
69000bd4d71fe0858f9a4a067912766bb4d4f4436ddccff263767aae0eff2a0a  onie-installer-arm64-bananapi_bpi_r3-r0
```

## Physical SD installation, 2026-12-22

A fresh clone of public revision `ba3ae3154016066a2fd2117ccc0c81b348f16667`
passed `make all provisioned test` with the AArch64 Bootlin GCC 8.4 toolchain.
Both installer executables matched the original builds byte for byte. The
following test used the provisioned binary whose hash appears above.

### Fixture and preparation

The original MT7986A BPI-R3 had a single 16 GB microSD card, a serial console
at 115200 baud and one direct, isolated Ethernet link on WAN. LAN and SFP
were disconnected. Existing BL2 and U-Boot 2024.10 remained in place.
Both GPT copies and the redundant environment were saved and checked before
preparing slots. All changes to the layout and boot menu were separate lab
preparation. The installer does not perform those steps.

| Partition | Start in 512-byte sectors | Size | Use |
| --- | ---: | ---: | --- |
| 2 | 8192 | 512 KiB | Two 256 KiB environment copies |
| 5 | 1048576 | 16 MiB | ONIE-BOOT, raw recovery FIT |
| 7 | 1081344 | 128 MiB | Initially zero-filled production slot |

The recovery FIT used a local variant of the BPI-R3 rescue build r3-922c46d54ae6
with Linux 6.12.123, the board's SD device-tree overlay and built-in MMC,
MMC block, MediaTek MMC, fixed-voltage regulator and GPT support. It included
the card-specific enrollment profile, OpenWrt's MMC-capable environment tools
and a writable /var/lock. This private fixture image is outside the repository.
The published RAM-only rescue kernel cannot perform the SD installation.

### Observed results

1. U-Boot verified the recovery FIT against its SHA-256 and started ONIE
   from the SD card. A serial watcher interrupted the first automatic boot
   at the menu. After that watcher was corrected the unassisted default path
   through `nos_bootcmd=run onie_bootcmd` reached ONIE.
2. ONIE received the provisioned package into tmpfs. Its whole-file SHA-256
   matched the independent host build. Direct `--verify` succeeded. The
   operator ran `onie-nos-install file:///tmp/ow-install`. The installer
   verified nos_bootcmd, ONIE reported success and rebooted automatically.
3. OpenWrt 25.12.7 r33553-be3d18fc70 booted Linux 6.12.122. The kernel mapped
   mmcblk0p7 to /dev/fit0 and /dev/fitrw. SquashFS was mounted read-only
   at /rom and F2FS read-write at /overlay. All 12,283,904 bytes through
   the end of the root filesystem matched the factory FIT after first boot.
   The writable area changes when the overlay is initialized.
4. Copper WAN reported 1000 Mb/s full duplex. Four 1472-byte ICMPv4 payloads
   reached the directly attached host and all replies returned. The temporary
   IPv4 address was removed. WAN and SFP1 belonged to br-wan. LAN1–4 and
   SFP2 belonged to br-lan. The unconnected ports had no carrier and were
   not exercised for forwarding.
5. After committing a temporary UCI marker, a software reset to U-Boot and
   `run onie_bootcmd` returned to ONIE. The installed NOS boot selection
   persisted. Recovery FIT readback matched. BL2, FIP and the two original
   data extents retained their pre-test hashes.
6. A software reboot from ONIE automatically selected OpenWrt again.
   The serial trace identified a software reset. The committed UCI marker
   survived, /dev/fitrw was mounted read-write, and the /dev/fit0 SHA-256
   matched the extracted release SquashFS
   (`a5ebaf6f81ee264d86cd1e16f00d11ca99c1ccf955eb9721ff3802877ca2920f`).
   The WAN link returned at 1 Gb/s full duplex. The test marker was removed.

## Cold boot of the installed OpenWrt system, 2026-12-23

After power was removed and restored, the serial capture showed
`WDT: Cold boot`. Without operator input, U-Boot 2024.10 loaded the production
FIT from MMC0 sector 1081344. All four reported FIT integrity checks passed.
OpenWrt 25.12.7 r33553-be3d18fc70 reached the serial console on Linux 6.12.122.
The system mounted SquashFS read-only at `/rom` and F2FS read-write at
`/overlay`. The UCI marker had already been removed, so the saved-setting
test covers software resets only.

Both GPT copies matched the prepared lab layout. The saved boot commands
still selected sector 1081344 for OpenWrt and sector 1048576 for ONIE.
Readback over the serial console confirmed these SHA-256 values against
the original host artifacts.

| Region | Bytes checked | SHA-256 |
| --- | ---: | --- |
| OpenWrt FIT through the end of SquashFS, partition 7 | 12,283,904 | `8fcc559c973031adac0ec5670e7e081c5b001f0e674ea31051e84d11be3ac689` |
| SquashFS, `/dev/fit0` | 6,291,456 | `a5ebaf6f81ee264d86cd1e16f00d11ca99c1ccf955eb9721ff3802877ca2920f` |
| ONIE recovery FIT, partition 5 | 6,059,752 | `23ec16ce6d8d599909686f1290186349d3f022bffe174dc1ad56c7e1b101ec3b` |

WAN, LAN1 and LAN2 each negotiated 1 Gb/s full duplex. WAN entered the
forwarding state on `br-wan`, and LAN1 and LAN2 did so on `br-lan`. These
observations cover link and bridge state only. LAN traffic, throughput
and port isolation were not tested.

### Boot warnings and limits

On both warm and cold OpenWrt boots, the MediaTek PCIe controller reported
`detect.quiet` and probe error `-110`. No PCIe devices enumerated after the
cold boot. The cause is undetermined. U-Boot also reported `FDT_ERR_EXISTS`
when adding the ramoops node. Linux registered the ramoops backend.

The cold start exercised automatic OpenWrt boot. The return to ONIE was
tested separately using a software reset. Automatic discovery, upgrades,
uninstall, interrupted-write recovery, other board variants and full ONIE
compliance remain unverified.
