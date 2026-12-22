# BPI-R3 validation, 2026-12-22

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

## Remaining qualification

The provisioned package stayed on the host. A spare bootable ONIE card with a
blank production slot and storage-enabled rescue is required for a successful
persistent ONIE installation, environment activation and OpenWrt kernel boot.
Check the actual /dev/fit0 root mount, writable overlay, WAN/LAN mapping and
configuration persistence through a cold boot, then exercise ONIE recovery.
These have no pass result from the RAM test.
