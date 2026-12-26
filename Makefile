# Bare-Metal Makefile for STM32F746G-Discovery (60 FPS RGB565 Video & SDHC Player)
TARGET = tft_video_f7

TOOLCHAIN_PATH ?=
PREFIX = $(TOOLCHAIN_PATH)arm-none-eabi-

CC      = $(PREFIX)gcc
AS      = $(PREFIX)gcc -x assembler-with-cpp
CP      = $(PREFIX)objcopy
SZ      = $(PREFIX)size
HEX     = $(CP) -O ihex
BIN     = $(CP) -O binary -S

CPU     = -mcpu=cortex-m7
FPU     = -mfpu=fpv5-sp-d16
FLOAT   = -mfloat-abi=hard
MCU     = $(CPU) -mthumb $(FPU) $(FLOAT)

INCLUDES = -IInc
CFLAGS   = $(MCU) $(INCLUDES) -O2 -Wall -fdata-sections -ffunction-sections

LDSCRIPT = STM32F746NGHX_FLASH.ld
LDFLAGS  = $(MCU) -T$(LDSCRIPT) -Wl,-Map=$(TARGET).map,--cref -Wl,--gc-sections

C_SOURCES = \
Src/main.c \
Src/sys_clock.c \
Src/sdram.c \
Src/ltdc.c \
Src/dma2d.c \
Src/sdmmc.c \
Src/diskio.c \
Src/ff.c \
Src/touchscreen.c \
Src/media_player.c

ASM_SOURCES = \
Startup/startup_stm32f746nghx.s

OBJS = $(C_SOURCES:.c=.o) $(ASM_SOURCES:.s=.o)

all: $(TARGET).elf $(TARGET).bin $(TARGET).hex

%.o: %.c
	$(CC) -c $(CFLAGS) $< -o $@

%.o: %.s
	$(AS) -c $(CFLAGS) $< -o $@

$(TARGET).elf: $(OBJS)
	$(CC) $(OBJS) $(LDFLAGS) -o $@
	$(SZ) $@

$(TARGET).bin: $(TARGET).elf
	$(BIN) $< $@

$(TARGET).hex: $(TARGET).elf
	$(HEX) $< $@

clean:
	rm -f $(OBJS) $(TARGET).elf $(TARGET).bin $(TARGET).hex $(TARGET).map

flash: $(TARGET).bin
	STM32_Programmer_CLI -c port=SWD -w $(TARGET).bin 0x08000000 -v -rst

.PHONY: all clean flash
