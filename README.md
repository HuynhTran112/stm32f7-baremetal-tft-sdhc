# STM32F746 Bare-Metal 60 FPS Video Playback and SDHC Storage System

[![MCU](https://img.shields.io/badge/MCU-STM32F746NG%20(Cortex--M7%20%40%20216MHz)-0284C7.svg)](https://www.st.com/en/microcontrollers-microprocessors/stm32f746ng.html)
[![Firmware](https://img.shields.io/badge/Firmware-100%25%20Bare--Metal%20C%20(No%20HAL%2FLL)-4F46E5.svg)](#system-architecture)
[![Display](https://img.shields.io/badge/Display-480x272%20RGB565%20%40%2060%20FPS%20(LTDC)-0D9488.svg)](#ltdc-scanout-and-vblank-double-buffering)
[![Storage](https://img.shields.io/badge/Storage-4--Bit%20SDMMC1%2048%20MHz%20%2B%20FatFs-D97706.svg)](#4-bit-sdmmc1-driver-and-fatfs-streaming)

A register-level video player and FAT32 storage subsystem written in bare-metal C (direct RM0385 registers, no ST HAL or LL libraries) for the **STM32F746G-Discovery** board. It streams uncompressed `480 x 272` RGB565 frames from a MicroSD SDHC card into external `8 MB` SDRAM at ~`60 FPS`, synchronizes framebuffer swaps to vertical blanking (`LTDC_SRCR_VBR`) for tear-free playback, supports capacitive touch controls (`FT5336` over `I2C3`), and handles mid-playback SD card removal by dropping cleanly to a color-bar standby screen without needing a reset.

---

## Table of Contents

- [Hardware Demonstration](#hardware-demonstration)
- [System Architecture](#system-architecture)
- [Clock Tree, Cache Policy, and External SDRAM](#clock-tree-cache-policy-and-external-sdram)
- [4-Bit SDMMC1 Driver and FatFs Streaming](#4-bit-sdmmc1-driver-and-fatfs-streaming)
- [LTDC Scanout and VBlank Double Buffering](#ltdc-scanout-and-vblank-double-buffering)
- [Touch UI and Fail-Safe SD Card Removal](#touch-ui-and-fail-safe-sd-card-removal)
- [Hardware Pinout](#hardware-pinout)
- [Build, Flash, and Video Conversion](#build-flash-and-video-conversion)
- [Project Structure](#project-structure)
- [Design Tradeoffs](#design-tradeoffs)
- [Author](#author)

---

## Hardware Demonstration

<p align="center">
  <a href="https://www.youtube.com/watch?v=ZdNipP22rUw" target="_blank" rel="noopener noreferrer">
    <img src="https://img.youtube.com/vi/ZdNipP22rUw/hqdefault.jpg" alt="STM32F746 Bare-Metal 60 FPS Video Player Demo" width="72%">
  </a>
  <br>
  <em>Full hardware demonstration on YouTube: <a href="https://www.youtube.com/watch?v=ZdNipP22rUw" target="_blank" rel="noopener noreferrer">https://www.youtube.com/watch?v=ZdNipP22rUw</a></em>
</p>

---

## System Architecture

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="img/arch_tft_pipeline_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="img/arch_tft_pipeline_light.svg">
    <img alt="STM32F746 Bare-Metal 60 FPS Video and SDHC Architecture" src="img/arch_tft_pipeline_light.svg" width="100%">
  </picture>
</p>

| Subsystem | Register Configuration (`Inc/reg.h`, `Src/*.c`) | Operating Rate |
| :--- | :--- | :--- |
| **Core & Bus Clocks** | `25 MHz` HSE -> PLL `432 MHz / 2` (`PWR` Over-Drive Scale 1), `7` Flash WS + ART | `216 MHz` `HCLK`, `54 MHz` `APB1`, `108 MHz` `APB2` |
| **FMC External SDRAM** | Micron `MT48LC4M32B2B5-6A` wired `16-bit` @ `108 MHz`, `CAS = 2`, refresh `1667` | `8 MB` usable (`2 x 261,120 B` framebuffers) |
| **SDMMC1 Storage** | `4-bit` SDHC LBA mode, divider bypassed (`BYPASS = 1` off `48 MHz` `PLL48CLK`), `CMD18` | `~18 MB/s` sequential read (`510` sectors / frame) |
| **LTDC Display** | `480 x 272` RGB565 (`Layer 1`), `9.6 MHz` `PLLSAI` pixel clock, `LTDC_SRCR_VBR` | `59.3 Hz` (`~60 FPS`, `15.48 MB/s` video rate) |
| **Touch Input** | FocalTech `FT5336` (`0x38`) on `I2C3 @ 400 kHz` (`PH7/PH8`) + `EXTI13` latch (`PI13`) | `~70 Hz` touch report rate |

---

## Clock Tree, Cache Policy, and External SDRAM

Running the STM32F746 at `216 MHz` from its `25 MHz` crystal (`PLLM = 25`, `PLLN = 432`, `PLLP = 2`, `PLLQ = 9` -> `48 MHz`) requires stepping through the `PWR` Over-Drive handshake (`ODEN`/`ODRDY` then `ODSWEN`/`ODSWRDY`) and setting `FLASH_ACR` to `7` wait states with Prefetch and the ART Accelerator active before switching `SYSCLK` (`Src/sys_clock.c`).

For cache coherency, `CPU_Cache_Enable()` turns on the Cortex-M7 **L1 Instruction Cache** and branch prediction (`SCB->CCR |= SCB_CCR_IC | (1 << 18)`), while **leaving L1 Data Cache off** (`SCB->CCR &= ~SCB_CCR_DC`). Because LTDC and DMA2D access external SDRAM directly over the AHB bus matrix without snooping CPU cache lines, keeping D-Cache disabled guarantees that pixel data written by `f_read()` and bitmap text loops lands directly in physical SDRAM (`dsb` barrier before buffer swap) without dirty-line artifacts.

On the STM32F746G-Discovery board, the Micron `MT48LC4M32B2B5-6A` is a `128 Mbit` (`4M x 32-bit`) SDRAM chip with only its lower `16` data pins (`D0..D15`) wired to the MCU (UM1907 Section 6.5), providing **`8 MB`** of usable memory (`4096 rows x 256 cols x 4 banks x 16 bits`) at `0xC0000000`. `SDRAM_Init()` configures `38` `AF12` pins, runs the 5-step JEDEC sequence (`Clock Enable -> 100 us delay -> Precharge All -> 8x Auto-Refresh -> Load Mode Register 0x0220 -> Refresh Count 1667` at `108 MHz`), and verifies four distributed test words via `SDRAM_Test()` before starting the display.

---

## 4-Bit SDMMC1 Driver and FatFs Streaming

`SDMMC_Init()` (`Src/sdmmc.c`) brings up the card at `< 400 kHz` open-drain (`CLKDIV = 118`), stepping through `CMD0 -> CMD8 (0x1AA) -> ACMD41` (checking the `CCS` bit in `OCR` so SDHC/SDXC cards use **512-byte LBA sector addressing** rather than byte offsets), `CMD2`, `CMD3`, and `CMD7`. After `ACMD6` switches the card to a 4-bit bus, `SDMMC_CLKCR` enables clock-divider bypass (`BYPASS = 1`, `WIDBUS = 01b`, `HWFC_EN = 1`) to clock the 4-bit interface directly at `48 MHz`.

Each `480 x 272` RGB565 frame is `261,120` bytes — an exact multiple of `510` sectors (`510 x 512 = 261,120`). `SDMMC_ReadMultiBlocks()` issues `CMD18` (`READ_MULTIPLE_BLOCK`) and drains `SDMMC1->FIFO` 8 words at a time whenever the half-full flag (`RXFIFOHF`) asserts, terminating the burst with `CMD12` and retrying up to 3 times (polling `CMD13` for the `TRAN` state) if a transient CRC/timeout error occurs. ChaN FatFs sits on top in read-only mode (`Src/diskio.c`) to scan `/` for `.BIN` and `.RAW` clips and compute frame counts from file size.

---

## LTDC Scanout and VBlank Double Buffering

`PLLSAI` divides the `25 MHz` reference to a `9.60 MHz` pixel clock (`192 MHz / 5 / 4`). With Rocktech `RK043FN48H` blanking intervals programmed into `LTDC->SSCR..TWCR` (`TotalW = 41 + 13 + 480 + 32 = 566`, `TotalH = 10 + 2 + 272 + 2 = 286`), one full scan takes `566 x 286 = 161,876` pixel clocks:

$$f_{\text{refresh}} = \frac{9,600,000}{566 \times 286} \approx 59.30\text{ Hz}\; (16.86\text{ ms/frame})$$

Two full framebuffers sit in SDRAM (`FB0 = 0xC0000000`, `FB1 = 0xC0040000`). While `LTDC_Layer1` scans the front buffer out to the panel, the CPU streams the next frame from FatFs into the back buffer and draws the UI overlay. Calling `LTDC_SwapBuffers_VBlank()` writes the new address into `LTDC_Layer1->CFBAR`, sets `LTDC->SRCR = LTDC_SRCR_VBR` (Vertical Blanking Reload), and waits (with a bounded timeout) until hardware latches the pointer at the end of active line `272`. That locks playback to the panel refresh rate and prevents mid-scanline tearing.

---

## Touch UI and Fail-Safe SD Card Removal

`Src/touchscreen.c` drives the panel's FocalTech `FT5336` controller (`0x38`) over `I2C3` at `400 kHz` (`PH7/PH8`) and latches falling edges from `PI13` (`TS_INT`) in `EXTI->PR` (`EXTI13`). Using the hardware `EXTI` pending latch ensures quick finger taps are still caught even when they occur mid-way through a `~14 ms` SD frame read.

- **File Menu:** Shows up to 8 detected `.BIN`/`.RAW` files with their sizes in MB. You can tap any file directly to play it, short-press the physical User Button (`PI11`) to step through rows, hold `PI11 > 0.5 s` to start, or wait out the 4-second auto-play countdown.
- **Playback Controls:** Draws a live `FPS` readout in the top-left corner, touch buttons for **`<<` (`-2 s` / `120` frames)**, **`=` / `|>` (`Pause / Resume`)**, **`>>` (`+2 s`)**, and **`EXIT`**, plus a scrubbable bottom progress bar (`MM:SS / MM:SS`) that aligns `f_lseek()` jumps to exact `261,120-byte` frame boundaries. Videos loop automatically at EOF.
- **Hot SD Card Removal Recovery:** Before and during playback (including while paused or waiting in the menu), the firmware checks `SD_IsCardPresent()` — a 3-sample debounced read of the MicroSD slot switch on `PC13` — alongside `f_read()` status codes. Pulling the card mid-video closes the file handle immediately and drops back to an **8-bar color standby screen** (`MediaPlayer_RunGraphicsDemo()`) instead of hanging or looping garbage data. Pushing the card back in triggers a fresh FAT32 mount and reopens the file menu without a hardware reset.

---

## Hardware Pinout

<details>
<summary><b>Expand STM32F746G-Discovery On-Board Pin Map (UM1907 &amp; RM0385)</b></summary>

| Peripheral | Signal Group | STM32F746NG Pins | Mode / Notes |
| :--- | :--- | :--- | :--- |
| **FMC SDRAM (`8 MB`)** | Data `D0..D15` | `PD14..15, PD0..1, PE7..15, PD8..10` | `AF12`, 16-bit bus @ `108 MHz` |
| | Address `A0..A11`, `BA0..1` | `PF0..5, PF12..15, PG0..1, PG4..5` | `AF12`, 12-bit row / 8-bit col |
| | `SDCLK, SDCKE0, SDNE0, SDNWE` | `PG8, PC3, PH3, PH5` | `AF12` |
| | `SDNRAS, SDNCAS, NBL0..1` | `PF11, PG15, PE0..1` | `AF12` |
| **LTDC TFT (`480x272`)** | `R0..R7, G0..G7, B0..B7` | `PI15, PJ0..11, PJ13..15, PK0..2, PE4, PG12, PK4..6` | `PG12` uses **`AF9`**; all other RGB pins use `AF14` |
| | `CLK, HSYNC, VSYNC, DE` | `PI14, PI10, PI9, PK7` | `AF14` (`9.6 MHz` pixel clock) |
| | `LCD_DISP`, `LCD_BL_CTRL` | `PI12`, `PK3` | GPIO Output Push-Pull (sequenced after LTDC enable) |
| **SDMMC1 & Slot** | `D0..D3, CK, CMD` | `PC8..PC11, PC12, PD2` | `AF12`, pull-ups on `D0..D3` & `CMD`, `48 MHz` bypass |
| | `uSD_Detect` | `PC13` | GPIO Input Pull-Up (Active-Low when inserted, `3x` debounce) |
| **FT5336 Touch** | `I2C3_SCL`, `I2C3_SDA` | `PH7`, `PH8` | `AF4` Open-Drain @ `400 kHz` (`TIMINGR = 0x10320F13`) |
| | `TS_INT` | `PI13` | `EXTI13` Falling-Edge hardware latch |
| **User Controls** | `B_USER`, `LD1` | `PI11`, `PI1` | `PI11` Input Pull-Down; `PI1` Green LED |

</details>

---

## Build, Flash, and Video Conversion

### 1. Build Firmware
Requires `arm-none-eabi-gcc` (GNU Arm Embedded Toolchain or STM32CubeIDE):

```bash
git clone https://github.com/HuynhTran112/stm32f7-baremetal-tft-sdhc.git
cd stm32f7-baremetal-tft-sdhc

make -j8          # Cross-platform GNU Make
# Or on Windows PowerShell (auto-detects PATH or STM32CubeIDE toolchain):
.\build.ps1
```

### 2. Flash to STM32F746G-Discovery
```bash
STM32_Programmer_CLI -c port=SWD -w tft_video_f7.bin 0x08000000 -v -rst
# Or:
.\build.ps1 -Action flash
```

### 3. Convert Video Clips for the MicroSD Card
Format an SDHC card (`4 GB - 32 GB`) as **FAT32** (`32 KB` or `64 KB` cluster size reduces FAT table hops) and convert any `.mp4`, `.avi`, or `.gif` into raw `480 x 272` Little-Endian RGB565:

```bash
pip install opencv-python numpy
python tools/convert_video.py sample.mp4 car1.BIN --fps 60
```

Copy the `.BIN` files to the root of the card and insert it into the board.

---

## Project Structure

```text
stm32f7-baremetal-tft-sdhc/
├── Inc/
│   ├── reg.h                   # Direct memory-mapped register structs & bitmasks (RM0385)
│   ├── sys_clock.h             # 216 MHz Over-Drive PLL, PLLSAI & SysTick API
│   ├── sdram.h                 # External 8 MB FMC SDRAM map (FB0: 0xC0000000, FB1: 0xC0040000)
│   ├── ltdc.h                  # 480x272 timing & VBlank double-buffer swap interface
│   ├── dma2d.h                 # Chrom-ART 2D fill/copy helpers for UI toolbar & standby bars
│   ├── sdmmc.h                 # 4-bit 48 MHz SDMMC1 SDHC driver & PC13 card-detect API
│   ├── touchscreen.h           # FocalTech FT5336 I2C3 + EXTI13 touch driver API
│   ├── diskio.h / ff.h / ffconf.h / integer.h  # ChaN FatFs FAT32 headers
│   ├── font8x8.h               # 8x8 ASCII bitmap font table
│   └── media_player.h          # Directory scanner, touch playback UI & standby state machine
├── Src/
│   ├── main.c                  # Hardware bring-up & hot-plug supervisory loop
│   ├── sys_clock.c             # 216 MHz clock tree, 7 WS Flash, I-Cache ON / D-Cache OFF
│   ├── sdram.c                 # 5-step JEDEC SDRAM initialization & 4-point memory self-test
│   ├── ltdc.c                  # RK043FN48H GPIO AF9/AF14 pinmux, Layer 1 setup & VBR reload
│   ├── dma2d.c                 # Register-to-Memory FillRect & Memory-to-Memory CopyRect
│   ├── sdmmc.c                 # SDHC handshake, 48 MHz bypass, 8x unrolled CMD18 FIFO burst
│   ├── touchscreen.c           # Bare-metal I2C3 400 kHz master & EXTI13 tap latch
│   ├── diskio.c / ff.c         # Read-only SDMMC1 block bridge & ChaN FatFs engine
│   └── media_player.c          # File browser, VBlank playback loop, seek bar & standby screen
├── Startup/
│   └── startup_stm32f746nghx.s # Cortex-M7 vector table & Reset_Handler (.data / .bss init)
├── tools/convert_video.py      # OpenCV RGB565 480x272 raw stream converter
├── docs/                       # Register-level notes (SDMMC/FatFs, LTDC/SDRAM, video prep)
├── img/                        # Light & Dark architecture SVGs
├── STM32F746NGHX_FLASH.ld      # Flash (1 MB) & SRAM (320 KB) GCC linker script
├── Makefile / build.ps1        # Build & flash scripts
└── README.md
```

---

## Design Tradeoffs

Video pixels do not pass through `DMA2D`: `f_read()` writes each `261,120-byte` frame straight from `SDMMC1->FIFO` into the SDRAM back buffer, while `DMA2D_FillRect()` (Register-to-Memory mode) is used only for solid UI rectangles (menu rows, top toolbar buttons, seek bar, and the 8-bar standby pattern). Likewise, `SDMMC_ReadMultiBlocks()` drains `SDMMC1->FIFO` on the `216 MHz` CPU with an `8x` unrolled loop rather than `DMA2_Stream3`; at `~18 MB/s` (`~14 ms` per frame), polled burst reads easily clear the `16.86 ms` VBlank budget without introducing DMA/cache coherency edge cases. Finally, `disk_write()` returns `RES_WRPRT` by design so pulling the card mid-stream can never corrupt the FAT table.

---

## Author

- **Trần Huỳnh** — Bachelor of Engineering in Computer Engineering Technology, Ho Chi Minh City University of Technology and Education (HCMUTE)
- **Email:** [huynhtran30112004@gmail.com](mailto:huynhtran30112004@gmail.com)
- **GitHub:** [github.com/HuynhTran112](https://github.com/HuynhTran112)
