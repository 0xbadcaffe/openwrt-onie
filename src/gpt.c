#include "slot.h"

#ifdef PROVISIONED
#include <endian.h>
#include <string.h>
#include <unistd.h>

static uint32_t get32(const unsigned char *p)
{
    uint32_t n;
    memcpy(&n, p, sizeof(n));
    return le32toh(n);
}

static uint64_t get64(const unsigned char *p)
{
    return get32(p) | ((uint64_t)get32(p + 4) << 32);
}

static uint32_t crc32(const unsigned char *p, size_t n)
{
    uint32_t crc = UINT32_MAX;
    while (n--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

// Accept the primary GPT format used by the BPI-R3 OpenWrt release.
// Recovery of damaged tables is always a separate operator action.
bool check_gpt(int fd, const struct slot *target)
{
    static const unsigned char fit_type[16] = {0x83, 0xbe, 0xe9, 0xca, 0x5f, 0xb1,
                                               0xcc, 0x49, 0x86, 0x3f, 0x08, 0x1b,
                                               0x74, 0x4a, 0x2d, 0x93};
    static const unsigned char unused[16];
    static const unsigned char name[72] = "p\0r\0o\0d\0u\0c\0t\0i\0o\0n";
    unsigned char header[SECTOR], entries[128][128];
    if (!target->part || target->part > 128 ||
        pread(fd, header, sizeof(header), SECTOR) != sizeof(header) ||
        memcmp(header, "EFI PART", 8) || get32(header + 8) != 0x10000 ||
        get32(header + 12) != 92 || get64(header + 24) != 1 || get64(header + 40) < 34 ||
        get64(header + 48) >= get64(header + 32) || get64(header + 72) != 2 ||
        get32(header + 80) != 128 || get32(header + 84) != 128)
        return false;
    uint32_t checksum = get32(header + 16);
    memset(header + 16, 0, 4);
    if (crc32(header, 92) != checksum ||
        pread(fd, entries, sizeof(entries), 2 * SECTOR) != sizeof(entries) ||
        crc32((const unsigned char *)entries, sizeof(entries)) != get32(header + 88))
        return false;
    const unsigned char *slot = entries[target->part - 1];
    uint64_t start = get64(slot + 32), end = get64(slot + 40);
    if (memcmp(slot, fit_type, sizeof(fit_type)) || memcmp(slot + 56, name, sizeof(name)) ||
        start != target->start || end != target->start + target->sectors - 1 ||
        get64(slot + 48) != 0)
        return false;
    for (size_t i = 0; i < 128; ++i) {
        const unsigned char *p = entries[i];
        if (!memcmp(p, unused, sizeof(unused)))
            continue;
        uint64_t first = get64(p + 32), last = get64(p + 40);
        if (first < get64(header + 40) || first > last || last > get64(header + 48))
            return false;
        if (p != slot &&
            ((first <= end && last >= start) || !memcmp(p, fit_type, sizeof(fit_type)) ||
             !memcmp(p + 56, name, sizeof(name))))
            return false;
    }
    return true;
}
#endif
