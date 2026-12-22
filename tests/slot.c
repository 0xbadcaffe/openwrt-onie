#include "slot.h"
#include "release.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    struct slot slot;
    const char profile[] = "00112233445566778899aabbccddeeff 5 131072 131072\n";
    assert(parse_slot(profile, &slot));
    assert(slot.part == 5 && slot.start == 131072 && slot.sectors == 131072);
    assert(!parse_slot("00112233445566778899aabbccddeeff 5 0 131072\n", &slot));
    assert(!parse_slot("00112233445566778899aabbccddeeff 0 131072 131072\n", &slot));
    assert(!parse_slot("00112233445566778899aabbccddeeff 5 131072 12\n", &slot));
    assert(!parse_slot("00000000000000000000000000000000 1 131072 131072\n", &slot));
    assert(!parse_slot("00112233445566778899aabbccddeeff 1 131072 131072 x\n", &slot));
    char cmd[384];
    assert(!boot_command(cmd, 2, FIT_SIZE, 131072));
    assert(!boot_command(cmd, sizeof(cmd), SLOT_MIN, 131072));
    assert(!boot_command(cmd, sizeof(cmd), FIT_SIZE, 0));
    assert(!boot_command(cmd, sizeof(cmd), FIT_SIZE, 131073));
    assert(boot_command(cmd, sizeof(cmd), FIT_SIZE, 131072));
    assert(strstr(cmd, "0x58000000 0x20000 0x5e01 ") && strstr(cmd, "root=/dev/fit0") &&
           strstr(cmd, "#" CONFIG "#" SD_OVERLAY));

    FILE *fp = tmpfile();
    assert(fp);
    int fd = fileno(fp);
    unsigned char *data = malloc(FIT_SIZE);
    assert(data);
    memset(data, 0xa5, FIT_SIZE);
    assert(!install_fit(fd, SLOT_MIN, data, FIT_SIZE));
    assert(ftruncate(fd, SLOT_MIN) == 0);
    assert(!install_fit(fd, SLOT_MIN - 512, data, FIT_SIZE));
    assert(!install_fit(fd, SLOT_MAX + 512, data, FIT_SIZE));
    assert(!install_fit(fd, SLOT_MIN, data, 0));
    assert(pwrite(fd, "A", 1, SLOT_MIN-1) == 1);
    assert(!install_fit(fd, SLOT_MIN, data, FIT_SIZE));
    unsigned char byte;
    assert(pread(fd, &byte, 1, 0) == 1 && byte == 0);
    assert(pwrite(fd, "", 1, SLOT_MIN-1) == 1);
    assert(install_fit(fd, SLOT_MIN, data, FIT_SIZE));
    assert(!install_fit(fd, SLOT_MIN, data, FIT_SIZE));
    assert(pread(fd, &byte, 1, FIT_SIZE-1) == 1 && byte == 0xa5);
    assert(pread(fd, &byte, 1, FIT_SIZE) == 1 && byte == 0);
    fclose(fp);
    free(data);
    puts("PASS profile, boot arguments, size checks, blank slot, readback and overwrite refusal");
}
