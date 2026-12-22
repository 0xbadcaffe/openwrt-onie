#include "slot.h"
#include "release.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool read_exact(int fd, unsigned char *buf, size_t len, off_t pos)
{
    while (len) {
        ssize_t n = pread(fd, buf, len, pos);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        buf += n;
        pos += n;
        len -= (size_t)n;
    }
    return true;
}

bool install_fit(int fd, uint64_t capacity, const unsigned char *data, size_t len)
{
    unsigned char buf[65536];
    static const unsigned char zero[sizeof(buf)];
    if (capacity < SLOT_MIN || capacity > SLOT_MAX || capacity % SECTOR ||
        !len || len > capacity - (32ULL << 20))
        return false;
    // Fresh installations only. Refuse stale overlays even beyond the new FIT.
    for (uint64_t pos = 0; pos < capacity; pos += sizeof(buf)) {
        size_t n = capacity - pos < sizeof(buf) ? capacity - pos : sizeof(buf);
        if (!read_exact(fd, buf, n, (off_t)pos) || memcmp(buf, zero, n))
            return false;
    }
    for (size_t pos = 0; pos < len;) {
        ssize_t n = pwrite(fd, data + pos, len - pos, (off_t)pos);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        pos += (size_t)n;
    }
    if (fsync(fd))
        return false;
    for (size_t pos = 0; pos < len; pos += sizeof(buf)) {
        size_t n = len - pos < sizeof(buf) ? len - pos : sizeof(buf);
        if (!read_exact(fd, buf, n, (off_t)pos) || memcmp(buf, data + pos, n))
            return false;
    }
    return true;
}

bool boot_command(char *buf, size_t size, size_t len, uint64_t start)
{
    if (start < 131072 || start > UINT32_MAX || start % 2048 ||
        !len || len > SLOT_MIN - (32ULL << 20))
        return false;
    int n = snprintf(buf, size,
        "mmc dev 0 && mmc read 0x58000000 0x%llx 0x%zx && "
        "setenv bootargs root=/dev/fit0 rootwait && "
        "bootm 0x58000000#" CONFIG "#" SD_OVERLAY,
        (unsigned long long)start, (len + SECTOR - 1) / SECTOR);
    return n > 0 && (size_t)n < size;
}

#ifdef PROVISIONED
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

bool parse_slot(const char *text, struct slot *slot)
{
    char extra;
    if (sscanf(text, "%32[0-9a-f] %3u %12llu %12llu %c", slot->cid,
               &slot->part, &slot->start, &slot->sectors, &extra) != 4)
        return false;
    char canonical[128];
    snprintf(canonical, sizeof(canonical), "%s %u %llu %llu\n",
             slot->cid, slot->part, slot->start, slot->sectors);
    return !strcmp(canonical, text) && strlen(slot->cid) == 32 &&
           strspn(slot->cid, "0") != 32 && slot->part > 0 && slot->part <= 128 &&
           slot->start >= 131072 && !(slot->start % 2048) &&
           slot->start + slot->sectors <= (1ULL << 32) &&
           slot->sectors >= SLOT_MIN / SECTOR && slot->sectors <= SLOT_MAX / SECTOR;
}

static bool read_text(const char *name, char *buf, size_t size)
{
    int fd = open(name, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    if (fd < 0)
        return false;
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) &&
              !st.st_uid && !(st.st_mode & 022);
    ssize_t n = ok ? read(fd, buf, size) : -1;
    close(fd);
    if (n <= 0 || (size_t)n >= size || memchr(buf, 0, n))
        return false;
    buf[n] = 0;
    return true;
}

static bool matches(const char *name, const char *value)
{
    char text[256];
    return read_text(name, text, sizeof(text)) && !strcmp(text, value);
}

int open_slot(uint64_t *capacity, uint64_t *start)
{
    struct slot target;
    char text[1024], path[160], expected[96];
    // A trusted ONIE image must explicitly enroll a dedicated spare SD.
    if (!read_text("/etc/openwrt-onie.slot", text, sizeof(text)) ||
        !parse_slot(text, &target))
        return -1;
    snprintf(path, sizeof(path), "/dev/mmcblk0p%u", target.part);
    int fd = open(path, O_RDWR | O_CLOEXEC | O_EXCL | O_NOFOLLOW);
    if (fd < 0)
        return -1;
    struct stat st;
    int sector;
    if (fstat(fd, &st) || !S_ISBLK(st.st_mode) ||
        ioctl(fd, BLKGETSIZE64, capacity) || *capacity != target.sectors * SECTOR ||
        ioctl(fd, BLKSSZGET, &sector) || sector != SECTOR ||
        !matches("/sys/block/mmcblk0/device/type", "SD\n"))
        goto reject;
    snprintf(expected, sizeof(expected), "%s\n", target.cid);
    if (!matches("/sys/block/mmcblk0/device/cid", expected))
        goto reject;
    snprintf(path, sizeof(path), "/sys/block/mmcblk0/mmcblk0p%u/dev", target.part);
    snprintf(expected, sizeof(expected), "%u:%u\n", major(st.st_rdev), minor(st.st_rdev));
    if (!matches(path, expected))
        goto reject;
    snprintf(path, sizeof(path), "/sys/block/mmcblk0/mmcblk0p%u/start", target.part);
    snprintf(expected, sizeof(expected), "%llu\n", target.start);
    if (!matches(path, expected))
        goto reject;
    snprintf(path, sizeof(path), "/sys/block/mmcblk0/mmcblk0p%u/uevent", target.part);
    if (!read_text(path, text, sizeof(text)) ||
        !strstr(text, "\nPARTNAME=production\n"))
        goto reject;
    int disk = open("/dev/mmcblk0", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (disk < 0)
        goto reject;
    bool valid = !fstat(disk, &st) && S_ISBLK(st.st_mode);
    snprintf(expected, sizeof(expected), "%u:%u\n", major(st.st_rdev), minor(st.st_rdev));
    valid = valid && matches("/sys/block/mmcblk0/dev", expected) && check_gpt(disk, &target);
    close(disk);
    if (!valid)
        goto reject;
    *start = target.start;
    return fd;
reject:
    close(fd);
    return -1;
}
#endif
