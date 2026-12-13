# Dual-OS build workflow: CrossPoint (repo root) and InkDeck (inkdeck/) are two
# independent PlatformIO projects producing two app bins. The -ota0/-ota1
# filename suffixes are labels only: both slots in partitions.csv are the same
# size, app images are slot-agnostic, and the on-device SD flasher always
# writes whichever slot is currently passive.
#
# A "does not fit" / region-overflow link error from either build means that
# app outgrew the shared 0x640000 slot. Reconcile the canonical partitions.csv
# (or accept the two firmwares can no longer co-reside) — never enlarge one
# slot asymmetrically, that breaks swapping.
#
# Usage, from anywhere:  make -C tools all|crosspoint|inkdeck|clean

ROOT    := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
DIST    := $(ROOT)/dist
CP_ENV  ?= gh_release
CP_VER  := $(shell python3 -c "import configparser; c = configparser.ConfigParser(); c.read('$(ROOT)/platformio.ini'); print(c['crosspoint']['version'])" 2>/dev/null || echo unknown)
ID_ENV  ?= gh_release
ID_VER  := $(shell python3 -c "import configparser; c = configparser.ConfigParser(); c.read('$(ROOT)/inkdeck/platformio.ini'); print(c['inkdeck']['version'])" 2>/dev/null || echo unknown)

.PHONY: all crosspoint inkdeck clean

all: crosspoint inkdeck

crosspoint:
	cd $(ROOT) && pio run -e $(CP_ENV)
	mkdir -p $(DIST)
	cp $(ROOT)/.pio/build/$(CP_ENV)/firmware.bin $(DIST)/crosspoint-$(CP_VER)-ota0.bin
	@echo "CrossPoint app image -> $(DIST)/crosspoint-$(CP_VER)-ota0.bin"

inkdeck:
	cd $(ROOT)/inkdeck && pio run -e $(ID_ENV)
	mkdir -p $(DIST)
	cp $(ROOT)/inkdeck/.pio/build/$(ID_ENV)/firmware.bin $(DIST)/inkdeck-$(ID_VER)-ota1.bin
	@echo "InkDeck app image    -> $(DIST)/inkdeck-$(ID_VER)-ota1.bin"

clean:
	-cd $(ROOT) && pio run -t clean
	-cd $(ROOT)/inkdeck && pio run -t clean
	rm -rf $(DIST)
