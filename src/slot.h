#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SLOT_MIN (64ULL << 20)
#define SLOT_MAX (1024ULL << 20)
#define SECTOR 512u

// Caller owns fd. No bootloader calls occur in the storage path.
bool install_fit(int fd, uint64_t capacity, const unsigned char *data, size_t len);
bool boot_command(char *buf, size_t size, size_t len, uint64_t start);
#ifdef PROVISIONED
struct slot {
    char cid[33];
    unsigned int part;
    unsigned long long start, sectors;
};
bool parse_slot(const char *text, struct slot *slot);
bool check_gpt(int fd, const struct slot *target);
int open_slot(uint64_t *capacity, uint64_t *start);
#endif
