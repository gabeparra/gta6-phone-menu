CC ?= cc
CFLAGS ?= -O2 -g
ifeq ($(SANITIZE),1)
    CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
    LDFLAGS += -fsanitize=address,undefined
endif
WARNINGS := -std=c11 -Wall -Wextra -Werror -Wpedantic
PYTHON ?= python3
CREATOR_SRCS := src/creator_store.c src/prop_builds.c src/teleports.c
CREATOR_HDRS := src/creator_types.h src/creator_store.h src/prop_builds.h src/teleports.h
STREAM_SRCS := src/creator_host.c $(CREATOR_SRCS) src/stream_labels.c src/stream_effects.c src/stream_scene.c src/stream_traffic.c src/ps5_stream_world.c src/stream_trigger.c
STREAM_HDRS := src/creator_host.h $(CREATOR_HDRS) src/stream_effects.h src/stream_scene.h src/stream_internal.h src/ps5_stream_world.h src/stream_trigger.h
STREAM_TESTS := tests/test_cave_r6.c tests/check_r3_reference.py tests/test_prop_builds.c tests/test_teleports.c tests/test_cave_r3.c tests/test_creator.c tests/check_sandbox_reference.py tests/test_garage.c tests/test_cave_sandbox.c tests/test_cave_powers.c tests/cave_fixture.h tests/test_stream.c tests/test_ps5_stream_world.c tests/stream_world.h tests/stream_world.c tests/stream_receiver.c tests/test_receiver.py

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
               -mno-red-zone -mno-avx -msse2 -fno-slp-vectorize -fomit-frame-pointer

# DEBUG_HTTP=1 builds the hardware bring-up ELF: it adds the GET /debug routes and marks the version.
VERSION ?= 0.5
DEBUG_HTTP ?= 0
ifeq ($(DEBUG_HTTP),1)
    PS5_DEFS := -g -DPHONE_DEBUG_HTTP -DPHONE_MENU_VERSION='"$(VERSION)-debug"'
else
    PS5_DEFS := -g0 -DPHONE_MENU_VERSION='"$(VERSION)"'
endif

FLIGHT_SRCS := src/flight.c src/game_flight_tick.c
FLIGHT_HDRS := src/flight.h src/fmath.h src/game_flight_tick.h src/flight_natives.h
PHYS_SRCS := src/physique_probe.c src/physique_api.c
PHYS_HDRS := src/physique_probe.h src/physique_api.h
ADDON_SRCS := src/native_addons.c $(FLIGHT_SRCS) $(PHYS_SRCS)
ADDON_HDRS := src/native_addons.h $(FLIGHT_HDRS) $(PHYS_HDRS)
ADDON_TESTS := tests/test_game_tick.c tests/test_flight.c tests/runway.c tests/runway.h tests/test_physique.c tests/test_native_addons.c
PORTABLE_SRCS := $(STREAM_SRCS) src/garage.c src/vehicles.c src/vanilla_cheats.c src/addons.c src/player_stats.c src/phone_home.c src/phone_app.c src/http_server.c
PORTABLE_HDRS := $(STREAM_HDRS) src/garage.h src/cave_ipc.h src/gta6_offsets.h src/vehicles.h src/vanilla_cheats.h \
                 src/addons.h src/player_stats.h src/phone_home.h src/phone_app.h src/http_server.h src/ps5_injector.h

POWER_HDRS := src/cave_flight.h src/flight_natives.h src/cave_ui.h src/cave_tags.h src/cave_hud.h src/cave_weather.h src/cave_fall.h src/cave_props.h src/cave_teleports.h src/cave_alerts.h src/cave_powers.h src/cave_wanted.h src/cave_models.h src/cave_sandbox.h src/cave_camera.h src/cave_garage.h src/cave_guns.h
CAVE_BLOB_HDR := build/game_cave_blob.h
BOOT_BLOB_HDR := build/boot_cave_blob.h
ELF := build/gta6-phone-menu.elf
NOTICES := LICENSE LICENSE.Kerosene LICENSE.Physique COPYING.GPLv3 NOTICES.md
SOURCE_BUNDLE := build/gta6-phone-menu-source.tar.gz

.PHONY: all sdk cave ps5 inspect source test check-reference clean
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
		Makefile README.md docs/vehicles.md docs/stream-effects.md docs/creator-modules.md $(STREAM_TESTS) $(ADDON_TESTS) $(NOTICES) $(SDK_SOURCE) \
		src/ps5.c src/ps5_injector.c src/ps5_addons.c src/ps5_addons.h $(ADDON_SRCS) $(filter-out src/flight_natives.h,$(ADDON_HDRS)) src/game_cave.c $(POWER_HDRS) src/boot_cave.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) \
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

build/game_cave.o: src/game_cave.c Makefile $(POWER_HDRS) src/cave_ipc.h src/creator_types.h src/gta6_offsets.h | build
	$(CAVE_CC) $(CAVE_CFLAGS) -c $< -o $@

build/game_cave.elf: build/game_cave.o scripts/cave.ld $(SDK_DEP)
	$(PS5_LD) -m elf_x86_64 --gc-sections -T scripts/cave.ld -e PadReadStateHook --no-undefined $< -o $@

build/game_cave.bin: build/game_cave.elf
	$(PS5_OBJCOPY) -O binary $< $@

$(CAVE_BLOB_HDR): build/game_cave.bin build/game_cave.elf scripts/bin2header.py
	$(PYTHON) scripts/bin2header.py \
		--bin build/game_cave.bin --elf build/game_cave.elf --nm $(PS5_NM) \
		--out $@ --prefix GAME_CAVE --array kGameCaveBlob \
		--entry PadReadStateHook --ui-entry OnAcquireHook --script-entry ScriptTickHook \
		--sentinel 0x5249504150484F4E --hdr-sentinel 0x4844525050484F4E

build/boot_cave.o: src/boot_cave.c Makefile src/cave_ipc.h src/creator_types.h | build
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
	$(PS5_OBJCOPY) --dump-section .kerosene=- $(ELF) /dev/null | cmp LICENSE.Kerosene -
	$(PS5_OBJCOPY) --dump-section .physique=- $(ELF) /dev/null | cmp LICENSE.Physique -
ifeq ($(DEBUG_HTTP),0)
	! LC_ALL=C grep -aEq '/debug|debug_pin' $(ELF)
endif
	readelf -rW build/game_cave.elf
	readelf -rW build/boot_cave.elf
	ls -la build/game_cave.bin build/boot_cave.bin $(ELF)

# VERSION and DEBUG_HTTP are not file dependencies. Always relink when requested
# so switching from QA to release cannot silently ship the previous variant.
.PHONY: force-elf
$(ELF): force-elf src/ps5_addons.c src/ps5_addons.h $(ADDON_SRCS) $(ADDON_HDRS) build/vehicle_catalog.h src/ps5.c src/ps5_injector.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) $(CAVE_BLOB_HDR) $(BOOT_BLOB_HDR) $(SDK_DEP) $(NOTICES) Makefile | build
	$(PS5_CC) -std=c11 -Wall -Wextra -Werror -Wno-unreachable-code-generic-assoc -O2 -Isrc -Ibuild $(PS5_DEFS) \
		src/ps5.c src/ps5_injector.c src/ps5_addons.c $(ADDON_SRCS) $(PORTABLE_SRCS) -o $@
ifeq ($(DEBUG_HTTP),0)
	$(PS5_OBJCOPY) --strip-all $@
endif
	# Carry the licenses in the ELF without loading them into the game.
	$(PS5_OBJCOPY) --add-section .license=LICENSE --add-section .gpl3=COPYING.GPLv3 \
		--add-section .kerosene=LICENSE.Kerosene --add-section .physique=LICENSE.Physique --add-section .notices=NOTICES.md $@

test: build/test-flight build/test-game-tick build/test-physique build/test-native-addons build/test-phone-menu build/test-addons build/test-player-stats build/test-http build/test-stream build/test-ps5-stream-world build/test-cave-powers build/test-garage build/test-cave-sandbox build/test-prop-builds build/test-teleports build/test-cave-r3 build/test-cave-r6 build/test-creator build/test-receiver
	./build/test-flight
	./build/test-game-tick
	./build/test-physique
	./build/test-native-addons
	./build/test-phone-menu
	./build/test-addons
	./build/test-player-stats
	./build/test-http
	$(PYTHON) -B tests/test_catalog.py
	./build/test-stream
	./build/test-ps5-stream-world
	./build/test-cave-powers
	./build/test-garage
	./build/test-cave-sandbox
	./build/test-prop-builds
	./build/test-teleports
	./build/test-cave-r3
	./build/test-cave-r6
	./build/test-creator
	$(PYTHON) -B tests/test_receiver.py

build/vehicle_catalog.h: data/vehicles.csv scripts/vehicle_catalog.py | build
	$(PYTHON) scripts/vehicle_catalog.py $< $@

build/test-flight: tests/test_flight.c tests/runway.c tests/runway.h src/flight.c $(FLIGHT_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-game-tick: tests/test_game_tick.c $(FLIGHT_SRCS) $(FLIGHT_HDRS) src/cave_ipc.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-physique: tests/test_physique.c $(PHYS_SRCS) $(PHYS_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -DPHYS_TEST_DIAGNOSTICS -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-native-addons: tests/test_native_addons.c $(STREAM_SRCS) $(ADDON_SRCS) $(ADDON_HDRS) src/addons.c src/http_server.c src/vehicles.c src/vanilla_cheats.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-phone-menu: tests/test_phone_menu.c $(PORTABLE_SRCS) src/ps5_injector.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild tests/test_phone_menu.c $(PORTABLE_SRCS) src/ps5_injector.c $(LDFLAGS) -lm -o $@

build/test-addons: tests/test_addons.c $(PORTABLE_SRCS) src/ps5_injector.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild tests/test_addons.c $(PORTABLE_SRCS) src/ps5_injector.c $(LDFLAGS) -lm -o $@

build/test-player-stats: tests/test_player_stats.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild tests/test_player_stats.c $(PORTABLE_SRCS) $(LDFLAGS) -lm -o $@

build/test-http: tests/test_http.c $(STREAM_SRCS) src/http_server.c src/vanilla_cheats.c src/vehicles.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-stream: tests/test_stream.c tests/stream_world.c tests/stream_world.h $(STREAM_SRCS) $(STREAM_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-garage: tests/test_garage.c src/garage.c src/vehicles.c src/garage.h src/vehicles.h src/cave_ipc.h src/creator_types.h build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild $(filter %.c,$^) $(LDFLAGS) -o $@

check-reference:
	$(PYTHON) -B tests/check_sandbox_reference.py "$(REF)"
	$(PYTHON) -B tests/check_r3_reference.py "$(REF)"

build/test-prop-builds: tests/test_prop_builds.c src/prop_builds.c src/creator_store.c $(CREATOR_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-teleports: tests/test_teleports.c src/teleports.c src/creator_store.c $(CREATOR_HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-creator: tests/test_creator.c $(STREAM_SRCS) $(STREAM_HDRS) src/cave_ipc.h src/gta6_offsets.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-cave-r6: tests/test_cave_r6.c tests/cave_fixture.h src/ps5_injector.c src/ps5_injector.h $(POWER_HDRS) src/cave_ipc.h src/creator_types.h src/gta6_offsets.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-cave-r3: tests/test_cave_r3.c tests/cave_fixture.h $(POWER_HDRS) src/cave_ipc.h src/creator_types.h src/gta6_offsets.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $< $(LDFLAGS) -lm -o $@

build/test-cave-sandbox: tests/test_cave_sandbox.c tests/cave_fixture.h $(POWER_HDRS) src/cave_ipc.h src/creator_types.h src/gta6_offsets.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $< $(LDFLAGS) -lm -o $@

build/test-cave-powers: tests/test_cave_powers.c tests/cave_fixture.h $(POWER_HDRS) src/cave_ipc.h src/creator_types.h src/gta6_offsets.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $< $(LDFLAGS) -lm -o $@

build/test-ps5-stream-world: tests/test_ps5_stream_world.c src/ps5_injector.c $(STREAM_SRCS) $(STREAM_HDRS) src/cave_ipc.h src/gta6_offsets.h src/ps5_injector.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc $(filter %.c,$^) $(LDFLAGS) -lm -o $@

build/test-receiver: tests/stream_receiver.c tests/stream_world.c tests/stream_world.h $(STREAM_SRCS) $(STREAM_HDRS) src/http_server.c src/vehicles.c src/vanilla_cheats.c $(PORTABLE_HDRS) build/vehicle_catalog.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -Isrc -Ibuild $(filter %.c,$^) $(LDFLAGS) -lm -o $@

.PHONY: test-stream
test-stream: test

clean:
	$(RM) $(ELF) $(SOURCE_BUNDLE) $(SOURCE_BUNDLE).tmp build/game_cave.o build/game_cave.elf build/game_cave.bin $(CAVE_BLOB_HDR) \
	      build/boot_cave.o build/boot_cave.elf build/boot_cave.bin $(BOOT_BLOB_HDR) \
	      build/test-flight build/test-game-tick build/test-physique build/test-native-addons build/test-phone-menu build/test-addons build/test-player-stats build/test-http build/test-stream build/test-ps5-stream-world build/test-cave-powers build/test-garage build/test-cave-sandbox build/test-prop-builds build/test-teleports build/test-cave-r3 build/test-cave-r6 build/test-creator build/test-receiver build/vehicle_catalog.h
