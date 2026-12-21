# SPDX-License-Identifier: MIT
#
# Builds the cgs-3ds client as a .3dsx (Homebrew Launcher / 3dslink / emulator).
#   make          build cgs-3ds.3dsx
#   make run      send it to a console running the Homebrew Launcher (3dslink)
#   make clean    remove build output

ifeq ($(strip $(DEVKITARM)),)
$(error DEVKITARM is not set. Install devkitPro (see docs/DEVELOPMENT.md) or use the devkitpro/devkitarm container)
endif

include $(DEVKITARM)/3ds_rules

TARGET      := cgs-3ds
BUILD       := build
SOURCES     := source
INCLUDES    :=

APP_TITLE       := Card Game Simulator
APP_DESCRIPTION := Card Game Simulator for Nintendo 3DS (homebrew)
APP_AUTHOR      := Finol Digital

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -O2 -Wall -Wextra -mword-relocations -ffunction-sections $(ARCH) \
            -D__3DS__ $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) -I$(CTRULIB)/include
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
CFLAGS   += -std=gnu11
LDFLAGS  := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(BUILD)/$(TARGET).map
LIBS     := -lcitro2d -lcitro3d -lctru -lm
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

.PHONY: all clean run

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

run: $(TARGET).3dsx
	3dslink $<

clean:
	rm -rf $(BUILD) $(TARGET).3dsx

-include $(OFILES:.o=.d)
