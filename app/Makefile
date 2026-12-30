# SPDX-License-Identifier: MIT
#
# Builds the cgs-3ds client as a .3dsx (Homebrew Launcher / 3dslink / emulator).
#   make          build cgs-3ds.3dsx
#   make cia      build cgs-3ds-dev.cia, signed for development consoles (needs makerom)
#   make send IP=<console>   build the .cia and send it over Wi-Fi to CGS Receiver
#   make run      send the .3dsx to a console running the Homebrew Launcher (3dslink)
#   make clean    remove build output
# SELFTEST=1 builds a scripted demo that saves screenshots (run `make clean` before and after).
#
# Compiles with devkitPro if DEVKITARM is set, otherwise in the devkitpro/devkitarm Docker image.

# Repo root, also when ../receiver/Makefile includes this file.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
META := $(ROOT)/app/meta

TARGET      ?= cgs-3ds
BUILD       := build
SOURCES     := source
INCLUDES    :=

APP_TITLE       ?= Card Game Simulator
APP_DESCRIPTION ?= Card Game Simulator for Nintendo 3DS (homebrew)
APP_AUTHOR      := Finol Digital

CIA_TITLE     ?= CGS3DS
CIA_CODE      ?= CTR-P-CGSD
CIA_UNIQUE_ID ?= 0xFF4C6

# Needed by `make cia`; not part of devkitPro. See docs/DEVELOPMENT.md.
MAKEROM ?= makerom

.PHONY: all cia clean run send

ifeq ($(strip $(DEVKITARM)),)

all:
	docker run --rm -u $$(id -u):$$(id -g) -v "$(ROOT)":/src \
		-w "/src/$(notdir $(CURDIR))" devkitpro/devkitarm make TARGET="$(TARGET)" \
		APP_TITLE="$(APP_TITLE)" APP_DESCRIPTION="$(APP_DESCRIPTION)" SELFTEST="$(SELFTEST)"

else

include $(DEVKITARM)/3ds_rules

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -O2 -Wall -Wextra -mword-relocations -ffunction-sections $(ARCH) \
            -D__3DS__ $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) -I$(CTRULIB)/include \
            -I$(PORTLIBS)/include $(if $(SELFTEST),-DSELFTEST)
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
CFLAGS   += -std=gnu11
LDFLAGS  := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(BUILD)/$(TARGET).map
LIBS     := -ljansson -lcitro2d -lcitro3d -lctru -lm
LIBDIRS  := -L$(CTRULIB)/lib -L$(PORTLIBS)/lib

CFILES   := $(wildcard $(SOURCES)/*.c)
CPPFILES := $(wildcard $(SOURCES)/*.cpp)
OFILES   := $(patsubst $(SOURCES)/%,$(BUILD)/%.o,$(CFILES) $(CPPFILES))

# Link with g++ once there is C++ code.
ifeq ($(strip $(CPPFILES)),)
LD := $(CC)
else
LD := $(CXX)
endif

all: $(TARGET).3dsx

$(TARGET).3dsx: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).smdh
	3dsxtool $< $@ --smdh=$(BUILD)/$(TARGET).smdh
	@echo built ... $@

$(BUILD)/$(TARGET).elf: $(OFILES)
	$(LD) $(LDFLAGS) $^ $(LIBDIRS) $(LIBS) -o $@

$(BUILD)/$(TARGET).smdh: $(APP_ICON) $(MAKEFILE_LIST) | $(BUILD)
	smdhtool --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" $(APP_ICON) $@

$(BUILD)/%.c.o: $(SOURCES)/%.c | $(BUILD)
	$(CC) -MMD -MP $(CFLAGS) -c $< -o $@

$(BUILD)/%.cpp.o: $(SOURCES)/%.cpp | $(BUILD)
	$(CXX) -MMD -MP $(CXXFLAGS) -c $< -o $@

$(BUILD):
	@mkdir -p $@

-include $(OFILES:.o=.d)

endif

# makerom runs on the host, not in the container.
cia: all
	$(MAKEROM) -f cia -target d -desc app:4 -rsf $(META)/cia.rsf \
		"-DCIA_TITLE=$(CIA_TITLE)" "-DCIA_CODE=$(CIA_CODE)" "-DCIA_UNIQUE_ID=$(CIA_UNIQUE_ID)" \
		-elf $(BUILD)/$(TARGET).elf -icon $(BUILD)/$(TARGET).smdh -banner $(META)/banner.bnr \
		-o $(TARGET)-dev.cia
	@echo built ... $(TARGET)-dev.cia

send: cia
	$(if $(IP),,$(error Usage: make send IP=<address shown by CGS Receiver>))
	curl --fail-with-body --connect-timeout 5 -T $(TARGET)-dev.cia http://$(IP):8000/

run: all
	3dslink $(TARGET).3dsx

clean:
	rm -rf $(BUILD) $(TARGET).3dsx $(TARGET)-dev.cia
