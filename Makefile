CC ?= cc
CFLAGS ?= -O2 -g
WARNINGS := -std=c11 -Wall -Wextra -Werror -Wpedantic
PYTHON ?= python3

SDK_RELEASE := v0.50
SDK_HASH := 2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
CACHE := .toolchain
LOCAL_CC := $(CACHE)/ps5-payload-sdk/bin/prospero-clang
SIBLING_SDK := $(abspath ../gta6-flying-cars/.toolchain/ps5-payload-sdk)

ifeq ($(origin PS5_PAYLOAD_SDK), undefined)
  ifneq ($(wildcard $(SIBLING_SDK)/bin/prospero-clang),)
    PS5_PAYLOAD_SDK := $(SIBLING_SDK)
  else
    PS5_PAYLOAD_SDK := $(CURDIR)/$(CACHE)/ps5-payload-sdk
  endif
endif

PS5_CC := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
PS5_LD := $(PS5_PAYLOAD_SDK)/bin/ld.lld
PS5_OBJCOPY := $(PS5_PAYLOAD_SDK)/bin/llvm-objcopy
PS5_NM := $(PS5_PAYLOAD_SDK)/bin/llvm-nm
CAVE_CC := clang

CAVE_CFLAGS := -std=c11 -Oz -ffunction-sections -fdata-sections -Wall -Wextra -Werror \
               -Isrc -target x86_64-sie-ps5 -fPIC -fvisibility=hidden -ffreestanding \
               -fno-builtin -fno-stack-protector -fno-plt -fno-jump-tables \
               -mno-red-zone -mno-avx -msse2

PORTABLE_SRCS := src/vehicles.c src/vanilla_cheats.c src/addons.c src/phone_app.c src/http_server.c
PORTABLE_HDRS := src/cave_ipc.h src/gta6_offsets.h src/vehicles.h src/vanilla_cheats.h \
                 src/addons.h src/phone_app.h src/http_server.h src/ps5_injector.h

CAVE_BLOB_HDR := build/game_cave_blob.h
BOOT_BLOB_HDR := build/boot_cave_blob.h
ELF := build/gta6-phone-menu.elf

.PHONY: all sdk cave ps5 inspect test clean
.DELETE_ON_ERROR:
all: test ps5

build $(CACHE):
	mkdir -p $@

$(CACHE)/sdk-$(SDK_RELEASE).zip: | $(CACHE)
	curl -fLsS --connect-timeout 10 --max-time 90 --retry 2 https://github.com/ps5-payload-dev/sdk/releases/download/$(SDK_RELEASE)/ps5-payload-sdk.zip -o $@
	echo '$(SDK_HASH)  $@' | sha256sum -c -

$(LOCAL_CC): $(CACHE)/sdk-$(SDK_RELEASE).zip
	echo '$(SDK_HASH)  $<' | sha256sum -c -
	unzip -qo $< -d $(CACHE)
	touch $@

ifeq ($(abspath $(PS5_CC)),$(abspath $(LOCAL_CC)))
SDK_DEP := $(LOCAL_CC)
else
SDK_DEP := $(PS5_CC)
endif
sdk: $(SDK_DEP)

build/game_cave.o: src/game_cave.c src/cave_ipc.h src/gta6_offsets.h | build
	$(CAVE_CC) $(CAVE_CFLAGS) -c $< -o $@

build/game_cave.elf: build/game_cave.o scripts/cave.ld $(SDK_DEP)
	$(PS5_LD) -m elf_x86_64 --gc-sections -T scripts/cave.ld -e PadReadStateHook --no-undefined $< -o $@

build/game_cave.bin: build/game_cave.elf
	$(PS5_OBJCOPY) -O binary $< $@

$(CAVE_BLOB_HDR): build/game_cave.bin build/game_cave.elf scripts/bin2header.py
	$(PYTHON) scripts/bin2header.py \
		--bin build/game_cave.bin --elf build/game_cave.elf --nm $(PS5_NM) \
		--out $@ --prefix GAME_CAVE --array kGameCaveBlob \
		--entry PadReadStateHook --ui-entry OnAcquireHook \
		--sentinel 0x5249504150484F4E --hdr-sentinel 0x4844525050484F4E

build/boot_cave.o: src/boot_cave.c src/cave_ipc.h | build
	$(CAVE_CC) $(CAVE_CFLAGS) -c $< -o $@

build/boot_cave.elf: build/boot_cave.o scripts/boot_cave.ld $(SDK_DEP)
	$(PS5_LD) -m elf_x86_64 --gc-sections -T scripts/boot_cave.ld -e BootMmapHook --no-undefined $< -o $@

build/boot_cave.bin: build/boot_cave.elf
	$(PS5_OBJCOPY) -O binary $< $@

$(BOOT_BLOB_HDR): build/boot_cave.bin build/boot_cave.elf scripts/bin2header.py
	$(PYTHON) scripts/bin2header.py \
		--bin build/boot_cave.bin --elf build/boot_cave.elf --nm $(PS5_NM) \
		--out $@ --prefix BOOT_CAVE --array kBootCaveBlob \
		--entry BootMmapHook --sentinel 0x424F4F5450484F4E

cave: $(CAVE_BLOB_HDR) $(BOOT_BLOB_HDR)
ps5: $(ELF)

inspect: $(ELF) build/game_cave.elf build/boot_cave.elf
	file $(ELF)
	readelf -rW build/game_cave.elf
	readelf -rW build/boot_cave.elf
	ls -la build/game_cave.bin build/boot_cave.bin $(ELF)

$(ELF): src/ps5.c src/ps5_injector.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) $(CAVE_BLOB_HDR) $(BOOT_BLOB_HDR) $(SDK_DEP) | build
	$(PS5_CC) -std=c11 -Wall -Wextra -Werror -O2 -g -Isrc -Ibuild \
		src/ps5.c src/ps5_injector.c $(PORTABLE_SRCS) -o $@

test: build/test-phone-menu build/test-addons
	./build/test-phone-menu
	./build/test-addons

build/test-phone-menu: tests/test_phone_menu.c $(PORTABLE_SRCS) src/ps5_injector.c $(PORTABLE_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc tests/test_phone_menu.c $(PORTABLE_SRCS) src/ps5_injector.c $(LDFLAGS) -lm -o $@

build/test-addons: tests/test_addons.c $(PORTABLE_SRCS) src/ps5_injector.c $(PORTABLE_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc tests/test_addons.c $(PORTABLE_SRCS) src/ps5_injector.c $(LDFLAGS) -lm -o $@

clean:
	$(RM) $(ELF) build/game_cave.o build/game_cave.elf build/game_cave.bin $(CAVE_BLOB_HDR) \
	      build/boot_cave.o build/boot_cave.elf build/boot_cave.bin $(BOOT_BLOB_HDR) \
	      build/test-phone-menu build/test-addons
