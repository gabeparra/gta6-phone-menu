CC ?= cc
CFLAGS ?= -O2 -g
WARNINGS := -std=c11 -Wall -Wextra -Werror -Wpedantic
PYTHON ?= python3

SDK_RELEASE := v0.50
SDK_HASH := 2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
SDK_COMMIT := 4122b714c7e7a9449d403812b9d640bf7a55af3f
SDK_SOURCE_HASH := 8c89615413d5d39624d8474c3dc414c45158a95e32107599163a2c71c4e280b4
GPL_HASH := 3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986
CACHE := .toolchain
SDK_SOURCE := $(CACHE)/sdk-$(SDK_COMMIT).tar.gz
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

PORTABLE_SRCS := src/vehicles.c src/vanilla_cheats.c src/addons.c src/player_stats.c src/phone_app.c src/http_server.c
PORTABLE_HDRS := src/cave_ipc.h src/gta6_offsets.h src/vehicles.h src/vanilla_cheats.h \
                 src/addons.h src/player_stats.h src/phone_app.h src/http_server.h src/ps5_injector.h

CAVE_BLOB_HDR := build/game_cave_blob.h
BOOT_BLOB_HDR := build/boot_cave_blob.h
ELF := build/gta6-phone-menu.elf
NOTICES := LICENSE COPYING.GPLv3 NOTICES.md
SOURCE_BUNDLE := build/gta6-phone-menu-source.tar.gz

.PHONY: all sdk cave ps5 inspect source test clean
.DELETE_ON_ERROR:
all: test ps5

build $(CACHE):
	mkdir -p $@

$(CACHE)/sdk-$(SDK_RELEASE).zip: | $(CACHE)
	curl -fLsS --connect-timeout 10 --max-time 90 --retry 2 https://github.com/ps5-payload-dev/sdk/releases/download/$(SDK_RELEASE)/ps5-payload-sdk.zip -o $@
	echo '$(SDK_HASH)  $@' | sha256sum -c -

$(SDK_SOURCE): | $(CACHE)
	curl -fLsS --connect-timeout 10 --max-time 90 --retry 2 https://github.com/ps5-payload-dev/sdk/archive/$(SDK_COMMIT).tar.gz -o $@
	echo '$(SDK_SOURCE_HASH)  $@' | sha256sum -c -

# Keep the exact runtime source with the menu sources even if upstream moves.
# Select build inputs explicitly so captures, binaries and local tools stay out.
source: $(SDK_SOURCE) | build
	echo '$(SDK_SOURCE_HASH)  $<' | sha256sum -c -
	tar -xOzf $< sdk-$(SDK_COMMIT)/LICENSE | cmp COPYING.GPLv3 -
	tar -czf $(SOURCE_BUNDLE).tmp --transform='s,^,gta6-phone-menu/,' \
		Makefile README.md docs/vehicles.md $(NOTICES) $(SDK_SOURCE) \
		src/ps5.c src/ps5_injector.c src/game_cave.c src/boot_cave.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) \
		scripts/bin2header.py scripts/vehicle_catalog.py data/vehicles.csv scripts/cave.ld scripts/boot_cave.ld \
		tests/test_phone_menu.c tests/test_addons.c tests/test_player_stats.c tests/test_http.c tests/test_catalog.py
	mv $(SOURCE_BUNDLE).tmp $(SOURCE_BUNDLE)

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
	echo '$(GPL_HASH)  COPYING.GPLv3' | sha256sum -c -
	$(PS5_OBJCOPY) --dump-section .license=- $(ELF) /dev/null | cmp LICENSE -
	$(PS5_OBJCOPY) --dump-section .gpl3=- $(ELF) /dev/null | cmp COPYING.GPLv3 -
	$(PS5_OBJCOPY) --dump-section .notices=- $(ELF) /dev/null | cmp NOTICES.md -
	readelf -rW build/game_cave.elf
	readelf -rW build/boot_cave.elf
	ls -la build/game_cave.bin build/boot_cave.bin $(ELF)

$(ELF): build/vehicle_catalog.h src/ps5.c src/ps5_injector.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) $(CAVE_BLOB_HDR) $(BOOT_BLOB_HDR) $(SDK_DEP) $(NOTICES) Makefile | build
	$(PS5_CC) -std=c11 -Wall -Wextra -Werror -O2 -g -Isrc -Ibuild \
		src/ps5.c src/ps5_injector.c $(PORTABLE_SRCS) -o $@
	# Carry the licenses in the ELF without loading them into the game.
	$(PS5_OBJCOPY) --add-section .license=LICENSE --add-section .gpl3=COPYING.GPLv3 \
		--add-section .notices=NOTICES.md $@

test: build/test-phone-menu build/test-addons build/test-player-stats build/test-http
	./build/test-phone-menu
	./build/test-addons
	./build/test-player-stats
	./build/test-http
	$(PYTHON) -B tests/test_catalog.py

build/vehicle_catalog.h: data/vehicles.csv scripts/vehicle_catalog.py | build
	$(PYTHON) scripts/vehicle_catalog.py $< $@

build/test-phone-menu: tests/test_phone_menu.c $(PORTABLE_SRCS) src/ps5_injector.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild tests/test_phone_menu.c $(PORTABLE_SRCS) src/ps5_injector.c $(LDFLAGS) -lm -o $@

build/test-addons: tests/test_addons.c $(PORTABLE_SRCS) src/ps5_injector.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild tests/test_addons.c $(PORTABLE_SRCS) src/ps5_injector.c $(LDFLAGS) -lm -o $@

build/test-player-stats: tests/test_player_stats.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild tests/test_player_stats.c $(PORTABLE_SRCS) $(LDFLAGS) -lm -o $@

build/test-http: tests/test_http.c src/http_server.c src/vanilla_cheats.c src/vehicles.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild $(filter %.c,$^) $(LDFLAGS) -lm -o $@

clean:
	$(RM) $(ELF) $(SOURCE_BUNDLE) $(SOURCE_BUNDLE).tmp build/game_cave.o build/game_cave.elf build/game_cave.bin $(CAVE_BLOB_HDR) \
	      build/boot_cave.o build/boot_cave.elf build/boot_cave.bin $(BOOT_BLOB_HDR) \
	      build/test-phone-menu build/test-addons build/test-player-stats build/test-http build/vehicle_catalog.h
