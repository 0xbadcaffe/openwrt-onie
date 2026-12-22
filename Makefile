CROSS_COMPILE ?= aarch64-linux-gnu-
BIN = build/onie-installer-arm64-bananapi_bpi_r3-r0
CFLAGS = -std=c11 -O2 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Wall -Wextra -Werror -fstack-protector-strong -D_FORTIFY_SOURCE=2 -Ibuild -Isrc
LDFLAGS = -Wl,-z,noexecstack,-z,relro,-z,now
SRC = src/main.c src/slot.c src/gpt.c

.PHONY: all verify test provisioned
all: verify
	$(CROSS_COMPILE)gcc $(CFLAGS) $(LDFLAGS) -static -s $(SRC) -o build/ram.elf
	python3 package.py build/ram.elf $(BIN).ram-test

verify:
	python3 release.py

provisioned: verify
	$(CROSS_COMPILE)gcc $(CFLAGS) $(LDFLAGS) -static -s -DPROVISIONED $(SRC) -o build/installer.elf
	python3 package.py build/installer.elf $(BIN)

test: verify
	$(CC) $(CFLAGS) $(LDFLAGS) -DPROVISIONED $(SRC) -o build/native
	$(CC) $(CFLAGS) $(LDFLAGS) -DPROVISIONED tests/slot.c src/slot.c src/gpt.c -o build/slot-test
	build/slot-test
	python3 tests/test.py
	$(CC) $(CFLAGS) -DPROVISIONED -fPIC -shared src/gpt.c -o build/gpt-test.so
	python3 tests/gpt.py
