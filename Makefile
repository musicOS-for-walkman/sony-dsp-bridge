# SPDX-License-Identifier: MIT
#
#   make test                run the tests (Linux; no Walkman or Sony file needed)
#   make test SANITIZE=address,undefined
#   make arm                 build for the player
#   make package             build/dsp-stock-dsp.tar.gz, ready to install

VERSION          ?= 0.1.0-dev
# The musicOS Buildroot release this is built for; see docs/building.md.
BUILDROOT_VERSION ?= 2026.02.3
CC               ?= cc
CROSS_CC         ?= arm-linux-gnueabihf-gcc
SANITIZE         ?=
BUILD            ?= build/$(if $(SANITIZE),$(subst $(comma),-,$(SANITIZE)),host)
comma            := ,

WIRE    := third_party/musicos-wire
WARN    := -std=c99 -pedantic -Wall -Wextra -Werror -Wshadow -Wvla
CPPFLAGS += -D_GNU_SOURCE -DBRIDGE_VERSION='"$(VERSION)"' -Isrc -I$(WIRE)/include
LIBS    := -lm -ldl -pthread
SAN     := $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-omit-frame-pointer -fno-sanitize-recover=all)
ARM     := -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard \
           -U_TIME_BITS -D_TIME_BITS=32 -U_FILE_OFFSET_BITS -D_FILE_OFFSET_BITS=64 \
           -ffunction-sections -fdata-sections -fstack-protector-strong

CORE    := src/main.c src/session.c src/plan.c src/catalog.c
WIRE_C  := $(WIRE)/json.c $(WIRE)/dsp_proto.c $(WIRE)/dsp_shm.c
HEADERS := $(wildcard src/*.h $(WIRE)/*.h $(WIRE)/include/wire/*.h)
BACKEND := src/backend_stock.c src/dsee.c src/vinyl.c src/stock_lib.c src/sha256.c

# Tests run the real bridge against a stand-in for the player's library.
FAKE    := $(CURDIR)/$(BUILD)/fake
FAKEDEF  = -DSTOCK_LIB_PATH='"$(FAKE)/libfake.so"' -DSTOCK_PARAM_DIR='"$(FAKE)"'
PROGRAM  = $(CC) $(WARN) $(CPPFLAGS) $(SAN) -O2 -g -o $@ $(CORE) $(BACKEND) $(WIRE_C) $(LIBS)

.PHONY: all test arm package clean
all: $(BUILD)/stock-dsp

$(BUILD)/stock-dsp: $(CORE) $(BACKEND) $(WIRE_C) $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(PROGRAM)

$(FAKE)/libfake.so: tests/fake_stock_lib.c tests/fake_params.sh src/stock_lib.h Makefile
	@mkdir -p $(@D)
	sh tests/fake_params.sh $(@D)
	$(CC) $(WARN) $(CPPFLAGS) -fPIC -shared -O1 -g -o $@ $<

$(BUILD)/stock-dsp-fake: $(FAKE)/libfake.so $(CORE) $(BACKEND) $(WIRE_C) $(HEADERS) Makefile
	$(PROGRAM) $(FAKEDEF) -DMUSICOS_RELEASE_PATH='"$(FAKE)/wm1a-release"' \
	  -DSTOCK_LIB_SHA256="\"$$(sha256sum $< | cut -c1-64)\""

$(BUILD)/stock-dsp-fake-wm1z: $(FAKE)/libfake.so $(CORE) $(BACKEND) $(WIRE_C) $(HEADERS) Makefile
	$(PROGRAM) $(FAKEDEF) -DMUSICOS_RELEASE_PATH='"$(FAKE)/wm1z-release"' \
	  -DSTOCK_LIB_SHA256="\"$$(sha256sum $< | cut -c1-64)\""

$(BUILD)/stock-dsp-untested: $(FAKE)/libfake.so $(CORE) $(BACKEND) $(WIRE_C) $(HEADERS) Makefile
	$(PROGRAM) $(FAKEDEF)

$(BUILD)/stock-dsp-missing: $(CORE) $(BACKEND) $(WIRE_C) $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(PROGRAM) -DSTOCK_LIB_PATH='"/nonexistent/lib.so"'

$(BUILD)/host_test: tests/host_test.c $(WIRE_C) $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(CC) $(WARN) $(CPPFLAGS) -O1 -g -o $@ tests/host_test.c $(WIRE_C) $(LIBS)

PROGRAMS := $(BUILD)/stock-dsp-fake $(BUILD)/stock-dsp-untested $(BUILD)/stock-dsp-missing $(BUILD)/stock-dsp-fake-wm1z
test: $(BUILD)/host_test $(PROGRAMS)
	$(BUILD)/host_test $(PROGRAMS)

build/arm/stock-dsp.bin: $(CORE) $(BACKEND) $(WIRE_C) $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(CROSS_CC) $(WARN) $(CPPFLAGS) $(ARM) -O2 -s -o $@ $(CORE) $(BACKEND) $(WIRE_C) \
	  -Wl,--gc-sections -Wl,-z,relro,-z,now $(LIBS)

arm: build/arm/stock-dsp.bin

build/arm/lib/libcxxrt.so.1: scripts/fetch-libcxx.sh
	CROSS_CC=$(CROSS_CC) sh scripts/fetch-libcxx.sh $(@D)

package: build/arm/stock-dsp.bin build/arm/lib/libcxxrt.so.1
	sh scripts/package.sh build/arm build $(VERSION) $(BUILDROOT_VERSION)

clean:
	rm -rf build
