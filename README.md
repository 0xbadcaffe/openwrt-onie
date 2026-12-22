# OpenWrt ONIE installer for Banana Pi BPI-R3

Standalone installer for `arm64-bananapi_bpi_r3-r0` with U-Boot. The default
build runs in RAM only. The persistent variant targets an **already provisioned
spare SD** with a dedicated, blank OpenWrt slot. The [hardware test](VALIDATION.md)
used a separately prepared, storage-enabled ONIE recovery environment.

## Scope

OpenWrt already provides [an ONIE image builder for x86 with EFI GRUB](https://github.com/openwrt/openwrt/commit/c7e8cffcb273e89336517cb6549a245bcf781e3c).
This standalone project targets the ARM64 BPI-R3, U-Boot, a raw FIT partition
and a pre-existing ONIE recovery path. It does not implement sysupgrade.
The installer runs in C. Python on the build host coordinates release signature
checks, FIT packaging, serial control and test comparisons. No Python runtime
is required on the target.

## Build

On Debian with a native C compiler and a static AArch64 cross toolchain, install
the following prerequisites. Run all build and test commands from this directory.

```sh
sudo apt install build-essential gcc-aarch64-linux-gnu libc6-dev-arm64-cross \
    python3 curl ca-certificates gnupg gpgv device-tree-compiler \
    python3-serial squashfs-tools
make
make test
(cd build && sha256sum -c onie-installer-*.ram-test.sha256)
```

Override `CROSS_COMPILE` with a toolchain prefix ending in a dash if needed.
The RAM artifact is `build/onie-installer-arm64-bananapi_bpi_r3-r0.ram-test`.
The board test requires Python 3 with pyserial and unsquashfs. Native slot,
packaging and partition checks in `make test` use regular files.

The build fetches the [official OpenWrt 25.12.7 Filogic files](https://downloads.openwrt.org/releases/25.12.7/targets/mediatek/filogic/)
and the [OpenWrt release key](https://github.com/openwrt/keyring/blob/master/gpg/0x1D53D1877742E911.asc).
It checks the signed manifest, primary and signing fingerprints, and both
download digests on each build. It extracts the factory production FIT at
sector 131072, matches its pin and verifies that the sysupgrade image begins
with the same bytes. The 541-byte sysupgrade trailer stays out of the slot.
The host checks the FIT configuration, SD overlay and embedded SquashFS.
Only the FIT accompanies the static AArch64 executable.

**Trust boundary.** The upstream signature covers the release checksums.
Authenticate the entire installer separately before execution. Use a trusted
build and an independent transfer of the wrapper hash, or a trusted signing
pipeline. A checksum delivered beside an untrusted executable cannot authenticate it.
Keep the artifacts out of automatic discovery directories. The program uses
`/proc/self/exe` and ONIE's `/usr/bin/sha256sum` to check the embedded image.
Do not strip or modify the final packaged ELF. Review OpenWrt component licenses
and source obligations before redistributing a binary.

## Physical RAM validation

Use a BPI-R3 already at the `ONIE-RECOVERY:/ #` rescue prompt on 115200 baud
serial. The harness requires the RAM rescue kernel with no MMC or MTD access,
tmpfs on /tmp, /var/tmp and /run, and an idle WAN interface with no IPv4.
Use a direct, isolated Ethernet link with an unused subnet. Keep all other
serial clients closed. The example assumes the laptop already has 192.0.2.1/24
on its dedicated port. Allow the temporary HTTP and readback connections on
that isolated link. Skip the test if the prerequisites do not hold.

Bring up the physical link from the rescue console if initially down.

```sh
ip link set eth0 up
ip link set wan up
```

On the laptop, run as a user with serial access.

```sh
python3 tests/board.py --serial /dev/ttyUSB0 --host 192.0.2.1 --peer 192.0.2.2/24
```

The harness transfers only the RAM package, checks its digest over serial and
tests rejection of a damaged copy. It invokes `onie-nos-install` with a local
file URL and expects **failure with installer status 1**. The RAM build has
the device writer and environment updater compiled out. It refuses an ordinary
install because ONIE may reboot after a successful installer exit.

The harness then calls `--ram-test` directly. This runs the same slot writer
on a new 64 MiB tmpfs file, checks readback, and returns the FIT to the laptop.
Only after an exact comparison does the laptop extract a small OpenWrt
userspace from those returned bytes. The Pi checks the transferred archive
and runs the shell and UCI in a temporary chroot on the rescue kernel.

The harness removes the temporary address and files. If serial communication
fails, inspect /tmp/owcheck.*, /tmp/openwrt-onie.*, /var/tmp/installer and
/run/install.rc before cleaning only this run's files. Remove the test address
if still present. Restore the original link states. For an initially down link
the console commands are

```sh
ip link set wan down
ip link set eth0 down
```

## Persistent installation on an enrolled lab card

`make provisioned` builds `build/onie-installer-arm64-bananapi_bpi_r3-r0`.
This command only produces a file on the build host. **Never run that package
against a card in service.** It cannot create a complete bootable card from
blank media. It assumes the following preparation.

* A trusted, storage-enabled ONIE rescue environment on the correct board,
  a tested independent recovery route and an audited U-Boot environment
  layout. U-Boot must use `nos_bootcmd` and start with its value set to
  `run onie_bootcmd`. Verify the mapping of U-Boot MMC 0 to Linux mmcblk0,
  FIT/overlay support, the load region at 0x58000000 and the environment
  offsets outside the slot. ONIE must have MMC-capable /usr/sbin/fw_printenv
  and /usr/sbin/fw_setenv configured for that environment and a writable
  lock directory. Validate the tools against a RAM copy first. The flash-only
  BusyBox applets supplied in the RAM rescue image do not support SD.
* A spare SD containing the boot firmware, ONIE recovery and a primary GPT
  with 128 entries of 128 bytes. Reserve exactly one zero-filled, unmounted
  partition named `production` of type `cae9be83-b15f-49cc-863f-081b744a2d93`.
  The start must be MiB-aligned at or above 64 MiB. Capacity must be between
  64 MiB and 1 GiB. The reference image uses partition 7, start 131072 and
  length 917504 in 512-byte sectors. A populated OpenWrt partition will fail
  the blank check.
* A root-owned /etc/openwrt-onie.slot in the trusted rescue image with no group
  or other write access. Its sole line contains the spare card's 32 lowercase
  hexadecimal CID, decimal partition number, start sector and sector count,
  separated by single spaces and terminated by a newline. No target can be
  passed on the command line. The CID is an operator safeguard, not a secret.

For an approved spare-card trial, transfer the provisioned executable to
/tmp/ow-install, verify its hash against the trusted build through serial and
invoke `onie-nos-install file:///tmp/ow-install` once. This **writes the spare
and U-Boot environment and may restart the board**. See the
[ONIE U-Boot NOS interface](https://opencomputeproject.github.io/onie/design-spec/uboot_nos_interface.html).

The installer checks the platform, card identity, block geometry, device
numbers, GPT checksums, type, name, overlap and fallback. It exclusively
opens the partition and checks every byte is zero before writing. It then
syncs, rereads and compares the FIT before setting and verifying nos_bootcmd.
The command loads the enrolled extent's FIT into RAM and selects the BPI-R3
configuration, SD overlay and root=/dev/fit0. The installer never repartitions
or installs boot firmware.

There is no atomic rollback or in-place upgrade. On a failed write, keep the
board in rescue and quarantine the partial slot. If environment activation
fails, inspect nos_bootcmd through serial before any reset. Use the verified
recovery boot path to restore the prior environment and prepare a fresh spare.
A verified readback alone cannot establish cold-boot persistence.
