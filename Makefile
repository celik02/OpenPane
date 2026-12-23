##############################################
# STM32F446RE — Bare-metal, CMSIS only
##############################################

TARGET   = dashboard
BUILD_DIR = build

DEBUG = 1
OPT   = -Og

######################################
# Sources
######################################
C_SOURCES = \
src/system_stm32f4xx.c

# Kernel + platform
CXX_SOURCES = \
src/main.cpp \
src/rtos.cpp \
src/sync.cpp \
src/logger.cpp \
src/fault_handlers.cpp \
src/syscalls.cpp \
src/fw_header.cpp

# Register-level peripheral drivers
CXX_SOURCES += \
src/drivers/clock.cpp \
src/drivers/usart2.cpp \
src/drivers/spi2.cpp \
src/drivers/epd7in5b.cpp \
src/drivers/usart1.cpp \
src/drivers/i2c1.cpp \
src/drivers/flash.cpp \
src/drivers/iwdg.cpp

# Services (tasks that own a peripheral)
CXX_SOURCES += \
src/display/display.cpp \
src/net/esp8266.cpp \
src/net/net_task.cpp \
src/app/content.cpp \
src/app/weather_app.cpp \
src/net/mqtt_client.cpp \
src/sensor/sensor_task.cpp \
src/ota/ota.cpp

# Portable logic shared with the host unit tests (lib/*.cpp)
LIB_SOURCES = \
lib/graphics.cpp \
lib/ui/demo_screen.cpp \
lib/fonts/mono14.cpp \
lib/fonts/mono20.cpp \
lib/fonts/mono28b.cpp \
lib/fonts/mono64b.cpp \
lib/net/at_engine.cpp \
lib/net/esp_at.cpp \
lib/net/http.cpp \
lib/net/http_client.cpp \
lib/json.cpp \
lib/weather.cpp \
lib/ui/weather_screen.cpp \
lib/net/mqtt_at.cpp \
lib/sensor/bme280_comp.cpp \
lib/sensor/sensor_data.cpp \
lib/crc32.cpp \
lib/ota/ota_format.cpp \
lib/ota/ota_writer.cpp \
lib/ota/boot_logic.cpp
CXX_SOURCES += $(LIB_SOURCES)

ASM_SOURCES = startup/startup_stm32f446xx.s

######################################
# Toolchain
######################################
# Override if the toolchain is not on PATH, e.g.
#   make TOOLCHAIN_DIR=/opt/arm-gnu-toolchain/bin/
TOOLCHAIN_DIR ?=
PREFIX = $(TOOLCHAIN_DIR)arm-none-eabi-
CC  = $(PREFIX)gcc
CXX = $(PREFIX)g++
AS  = $(PREFIX)gcc -x assembler-with-cpp
CP  = $(PREFIX)objcopy
SZ  = $(PREFIX)size
HEX = $(CP) -O ihex
BIN = $(CP) -O binary -S

######################################
# Flags
######################################
CPU      = -mcpu=cortex-m4
FPU      = -mfpu=fpv4-sp-d16
FLOAT    = -mfloat-abi=hard
MCU      = $(CPU) -mthumb $(FPU) $(FLOAT)

C_DEFS   = -DSTM32F446xx

# Firmware version (integer). OTA only accepts updates with a higher one:
#   make OTA=1 FW_VERSION=7
FW_VERSION ?= 6
C_DEFS  += -DFW_VERSION=$(FW_VERSION)

# make OTA=1 → link the app for slot A (0x08010000) behind the bootloader,
# into build/ota/, and patch size + CRC into its header (tools/fw_patch.py).
ifeq ($(OTA), 1)
BUILD_DIR = build/ota
LDSCRIPT  = linker/app_slot_a.ld
else
LDSCRIPT  = linker/stm32f446re.ld
endif

# make DEMO_NO_MUTEX=1 → logger skips its mutex (Phase 1 garbled-UART demo)
ifeq ($(DEMO_NO_MUTEX), 1)
C_DEFS  += -DDEMO_NO_MUTEX
endif

ROOT = $(abspath .)

C_INCLUDES = \
-I$(ROOT)/inc \
-I$(ROOT)/lib \
-I$(ROOT)/CMSIS/core \
-I$(ROOT)/CMSIS/device/Include

CFLAGS   = $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -Wall -fdata-sections -ffunction-sections
CXXFLAGS = $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -Wall -fdata-sections -ffunction-sections \
           -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics
ASFLAGS  = $(MCU) $(OPT) -Wall -fdata-sections -ffunction-sections

ifeq ($(DEBUG), 1)
CFLAGS   += -g -gdwarf-2
CXXFLAGS += -g -gdwarf-2
endif

CFLAGS   += -MMD -MP -MF"$(@:%.o=%.d)"
CXXFLAGS += -MMD -MP -MF"$(@:%.o=%.d)"

LDFLAGS  = $(MCU) -specs=nano.specs -Llinker -T$(LDSCRIPT) -lc -lm -lnosys \
           -Wl,-Map=$(BUILD_DIR)/$(TARGET).map,--cref -Wl,--gc-sections \
           -Wl,--no-warn-rwx-segments -Wl,--print-memory-usage

######################################
# Build
######################################
BEAR := $(shell command -v bear 2>/dev/null)

ifdef BEAR
ifndef BEAR_WRAP
.DEFAULT_GOAL := _bear_wrap
.PHONY: _bear_wrap
_bear_wrap:
	$(BEAR) -- $(MAKE) BEAR_WRAP=1 all
endif
endif

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin
ifeq ($(OTA), 1)
	@# Re-extract the .bin every time: the patched file is newer than the
	@# .elf, and a fast rebuild can land in the same second (make 3.81).
	$(BIN) $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).bin
	python3 tools/fw_patch.py $(BUILD_DIR)/$(TARGET).bin --copy-to $(BUILD_DIR)
endif

OBJECTS  = $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
vpath %.c $(sort $(dir $(C_SOURCES)))
OBJECTS += $(addprefix $(BUILD_DIR)/,$(notdir $(CXX_SOURCES:.cpp=.o)))
vpath %.cpp $(sort $(dir $(CXX_SOURCES)))
OBJECTS += $(addprefix $(BUILD_DIR)/,$(notdir $(ASM_SOURCES:.s=.o)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

$(BUILD_DIR)/%.o: %.c Makefile | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -Wa,-a,-ad,-alms=$(BUILD_DIR)/$(notdir $(<:.c=.lst)) $< -o $@

$(BUILD_DIR)/%.o: %.cpp Makefile | $(BUILD_DIR)
	$(CXX) -c $(CXXFLAGS) $< -o $@

$(BUILD_DIR)/%.o: %.s Makefile | $(BUILD_DIR)
	$(AS) -c $(ASFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) Makefile
	$(CXX) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

# Changing FW_VERSION on the command line does not touch any file, so make
# would not rebuild. The last version built is remembered in
# $(BUILD_DIR)/fw_version; when it differs, the objects that embed the
# version and the .elf are deleted. This happens while the Makefile is
# being READ ($(shell) at parse time), before make looks at timestamps —
# deleting them inside a recipe is too late, because make 3.81 has already
# cached their timestamps by then.
VERSION_OBJS = $(addprefix $(BUILD_DIR)/,fw_header.o main.o net_task.o ota.o)
ifneq ($(shell cat $(BUILD_DIR)/fw_version 2>/dev/null),$(FW_VERSION))
$(shell mkdir -p $(BUILD_DIR) && rm -f $(VERSION_OBJS) $(BUILD_DIR)/$(TARGET).elf && echo $(FW_VERSION) > $(BUILD_DIR)/fw_version)
endif

$(BUILD_DIR)/%.hex: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(HEX) $< $@

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(BIN) $< $@

$(BUILD_DIR):
	mkdir -p $@

clean:
	-rm -fR $(BUILD_DIR)

######################################
# Host unit tests (no ARM toolchain needed)
#
#   make test
#
# Builds every tests/test_*.cpp together with the portable code in lib/
# using the host compiler, then runs the doctest binary. Only pure logic
# lives in lib/ — no CMSIS, no registers — which is what makes this work.
######################################
HOST_CXX      ?= clang++
TEST_DIR       = tests
TEST_BUILD     = $(BUILD_DIR)/host-tests
TEST_SOURCES   = $(wildcard $(TEST_DIR)/test_*.cpp) $(TEST_DIR)/doctest_main.cpp $(LIB_SOURCES)
TEST_CXXFLAGS  = -std=c++17 -Wall -Wextra -g -O0 -fsanitize=address,undefined \
                 -I$(ROOT)/lib -I$(ROOT)/$(TEST_DIR) -I$(ROOT)/$(TEST_DIR)/vendor

test: $(TEST_BUILD)/run_tests
	$(TEST_BUILD)/run_tests

$(TEST_BUILD)/run_tests: $(TEST_SOURCES) $(wildcard lib/*.hpp) $(wildcard $(TEST_DIR)/*.hpp) | $(TEST_BUILD)
	$(HOST_CXX) $(TEST_CXXFLAGS) $(TEST_SOURCES) -o $@

$(TEST_BUILD):
	mkdir -p $@

######################################
# Screen preview on the PC
#
#   make preview   → build/preview-{demo,weather,offline}.ppm
#
# Renders lib/ui screens through the same band loop as the firmware.
######################################
preview: $(TEST_BUILD)/preview
	$(TEST_BUILD)/preview demo $(BUILD_DIR)/preview-demo.ppm
	$(TEST_BUILD)/preview weather $(BUILD_DIR)/preview-weather.ppm
	$(TEST_BUILD)/preview offline $(BUILD_DIR)/preview-offline.ppm

$(TEST_BUILD)/preview: tools/preview.cpp $(LIB_SOURCES) $(wildcard lib/*.hpp lib/*/*.hpp) | $(TEST_BUILD)
	$(HOST_CXX) -std=c++17 -O1 -Wall -I$(ROOT)/lib tools/preview.cpp $(LIB_SOURCES) -o $@

.PHONY: all clean flash test preview bootloader flash-bootloader flash-ota

flash: $(BUILD_DIR)/$(TARGET).elf
	openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
	        -c "program $(BUILD_DIR)/$(TARGET).elf verify reset exit"

######################################
# Phase 6 — bootloader + OTA images
#
#   make bootloader             → build/boot/bootloader.{elf,bin}   (0x08000000, 32 KB)
#   make OTA=1                  → build/ota/dashboard.bin, patched  (0x08010000)
#   make flash-ota              → flash both (first install, needs ST-LINK)
#   make OTA=1 FW_VERSION=7     → build/ota/openpane_v7.bin for tools/ota_publish.py
#
# The bootloader is its own small program: startup + CMSIS system file +
# the flash driver + the portable OTA logic from lib/. Same compiler flags.
######################################
BOOT_DIR     = build/boot
BOOT_SOURCES = bootloader/main.cpp src/drivers/flash.cpp \
               lib/crc32.cpp lib/ota/ota_format.cpp lib/ota/boot_logic.cpp lib/json.cpp
BOOT_OBJECTS = $(addprefix $(BOOT_DIR)/,$(notdir $(BOOT_SOURCES:.cpp=.o))) \
               $(BOOT_DIR)/system_stm32f4xx.o $(BOOT_DIR)/startup_stm32f446xx.o
BOOT_CXXFLAGS = $(MCU) $(C_DEFS) $(C_INCLUDES) -Os -g -Wall -fdata-sections -ffunction-sections \
                -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics
BOOT_LDFLAGS  = $(MCU) -specs=nano.specs -Llinker -Tlinker/bootloader.ld -lc -lnosys \
                -Wl,-Map=$(BOOT_DIR)/bootloader.map -Wl,--gc-sections \
                -Wl,--no-warn-rwx-segments -Wl,--print-memory-usage

bootloader: $(BOOT_DIR)/bootloader.bin

$(BOOT_DIR)/%.o: bootloader/%.cpp Makefile | $(BOOT_DIR)
	$(CXX) -c $(BOOT_CXXFLAGS) $< -o $@
$(BOOT_DIR)/%.o: src/drivers/%.cpp Makefile | $(BOOT_DIR)
	$(CXX) -c $(BOOT_CXXFLAGS) $< -o $@
$(BOOT_DIR)/%.o: lib/%.cpp Makefile | $(BOOT_DIR)
	$(CXX) -c $(BOOT_CXXFLAGS) $< -o $@
$(BOOT_DIR)/%.o: lib/ota/%.cpp Makefile | $(BOOT_DIR)
	$(CXX) -c $(BOOT_CXXFLAGS) $< -o $@
$(BOOT_DIR)/system_stm32f4xx.o: src/system_stm32f4xx.c Makefile | $(BOOT_DIR)
	$(CC) -c $(CFLAGS:-Og=-Os) $< -o $@
$(BOOT_DIR)/startup_stm32f446xx.o: startup/startup_stm32f446xx.s Makefile | $(BOOT_DIR)
	$(AS) -c $(ASFLAGS) $< -o $@

$(BOOT_DIR)/bootloader.elf: $(BOOT_OBJECTS)
	$(CXX) $(BOOT_OBJECTS) $(BOOT_LDFLAGS) -o $@
	$(SZ) $@
$(BOOT_DIR)/bootloader.bin: $(BOOT_DIR)/bootloader.elf
	$(BIN) $< $@

$(BOOT_DIR):
	mkdir -p $@

flash-bootloader: $(BOOT_DIR)/bootloader.elf
	openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
	        -c "program $(BOOT_DIR)/bootloader.elf verify exit"

# The PATCHED .bin goes to slot A — the .elf still has size/CRC = 0 in its
# header, and the bootloader would refuse it. Sector 2 (OTA metadata) is
# erased so no stale update is applied on the first boot.
flash-ota: $(BOOT_DIR)/bootloader.elf
	$(MAKE) OTA=1 all
	openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
	        -c "init" -c "reset halt" \
	        -c "flash erase_sector 0 2 2" \
	        -c "program $(BOOT_DIR)/bootloader.elf verify" \
	        -c "program build/ota/$(TARGET).bin 0x08010000 verify" \
	        -c "reset run" -c "exit"

-include $(wildcard $(BUILD_DIR)/*.d)