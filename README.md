# STM32F746 Bare-Metal 60 FPS Video Playback and SDHC Storage System

[![MCU](https://img.shields.io/badge/MCU-STM32F746NG%20(Cortex--M7%20%40%20216MHz)-0284C7.svg)](https://www.st.com/en/microcontrollers-microprocessors/stm32f746ng.html)
[![Firmware](https://img.shields.io/badge/Firmware-100%25%20Bare--Metal%20C%20(No%20HAL%2FLL)-4F46E5.svg)](#hardware-and-streaming-architecture)
[![Display](https://img.shields.io/badge/Display-480x272%20RGB565%20%40%2060%20FPS%20(LTDC)-0D9488.svg)](#ltdc-timing-and-vblank-double-buffering)
[![Storage](https://img.shields.io/badge/Storage-4--Bit%20SDMMC1%2048%20MHz%20%2B%20FatFs-D97706.svg)](#4-bit-sdmmc1-sdhc-driver-and-fatfs-integration)

Register-level multimedia playback and storage firmware written in **100% bare-metal C (direct RM0385 memory-mapped registers, no HAL or LL libraries)** for the **STM32F746G-Discovery** board. The system streams uncompressed `480 x 272` RGB565 video at **60 FPS** from a **FAT32 MicroSD SDHC card** into external **8 MB FMC SDRAM**, eliminates horizontal tearing via **VSYNC-synchronized double buffering (`LTDC_SRCR_VBR`)**, provides capacitive touch playback controls (`FT5336` over `I2C3`), and handles hot SD card removal by transitioning cleanly to a color-bar standby screen without a hardware reset.

---

## Table of Contents

- [Hardware Demonstration](#hardware-demonstration)
- [Hardware and Streaming Architecture](#hardware-and-streaming-architecture)
- [Clock Tree, Cache Policy, and FMC SDRAM](#clock-tree-cache-policy-and-fmc-sdram)
- [4-Bit SDMMC1 SDHC Driver and FatFs Integration](#4-bit-sdmmc1-sdhc-driver-and-fatfs-integration)
- [LTDC Timing and VBlank Double Buffering](#ltdc-timing-and-vblank-double-buffering)
- [Touch Controls and Fail-Safe SD Removal](#touch-controls-and-fail-safe-sd-removal)
- [Hardware Pinout](#hardware-pinout)
- [Build, Flash, and Video Conversion](#build-flash-and-video-conversion)
- [Project Structure](#project-structure)
- [Design Scope and Honest Tradeoffs](#design-scope-and-honest-tradeoffs)
- [Author](#author)

---

## Hardware Demonstration

<p align="center">
  <a href="https://www.youtube.com/watch?v=ZdNipP22rUw" target="_blank" rel="noopener noreferrer">
    <img src="https://img.youtube.com/vi/ZdNipP22rUw/hqdefault.jpg" alt="STM32F746 Bare-Metal 60 FPS Video Player Demo" width="72%">
  </a>
  <br>
  <em>Watch full hardware demonstration on YouTube: <a href="https://www.youtube.com/watch?v=ZdNipP22rUw" target="_blank" rel="noopener noreferrer">https://www.youtube.com/watch?v=ZdNipP22rUw</a></em>
</p>

---

## Hardware and Streaming Architecture

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="img/arch_tft_pipeline_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="img/arch_tft_pipeline_light.svg">
    <img alt="STM32F746 Bare-Metal 60 FPS Video and SDHC Architecture" src="img/arch_tft_pipeline_light.svg" width="100%">
  </picture>
</p>

| Subsystem | Configuration (`Inc/reg.h` & `Src/*.c`) | Measured / Derived Figure |
| :--- | :--- | :--- |
| **Core & Bus Clocks** | `25 MHz` HSE -> PLL `432 MHz / 2` (`PWR` Over-Drive Scale 1), `7` Flash WS + ART | `SYSCLK = 216 MHz`, `APB1 = 54 MHz`, `APB2 = 108 MHz` |
| **External FMC SDRAM** | `8 MB` (`16-bit` data bus @ `108 MHz`, `CAS = 2`, `4096`-row refresh `COUNT = 1667`) | `216 MB/s` peak bus rate; `2 x 261,120 B` framebuffers |
| **SDMMC1 Storage Bus** | `4-bit` SDHC LBA mode, divider bypassed (`BYPASS = 1` on `48 MHz` `PLL48CLK`), `CMD18` burst | `~18 MB/s` sequential read (`510` sectors / frame) |
| **LTDC Display Engine** | `480 x 272` RGB565 (`Layer 1`), `PLLSAI` pixel clock `9.6 MHz`, shadow reload `LTDC_SRCR_VBR` | **`60 FPS`** tear-free scanout (`15.67 MB/s` video stream) |
| **Capacitive Touch** | FocalTech `FT5336` (`0x38`) on `I2C3 @ 400 kHz` (`PH7/PH8`) + `EXTI13` falling-edge latch (`PI13`) | `~70 Hz` coordinate report rate |

---

## Clock Tree, Cache Policy, and FMC SDRAM

- **216 MHz Over-Drive Handshake (`Src/sys_clock.c`):** Enables `PWR` Scale 1 voltage output, locks the main PLL from the on-board `25 MHz` crystal (`PLLM = 25`, `PLLN = 432`, `PLLP = 2`, `PLLQ = 9` -> `48 MHz`), completes the `ODEN`/`ODRDY` and `ODSWEN`/`ODSWRDY` Over-Drive sequence required by RM0385 Section 5.1.4, and programs `FLASH_ACR` to `7` wait states with Prefetch and ART Accelerator enabled before switching `SYSCLK`.
- **Coherency-Safe L1 Cache Policy:** `CPU_Cache_Enable()` invalidates and enables the **Cortex-M7 L1 Instruction Cache and Branch Prediction** (`SCB->CCR |= SCB_CCR_IC | (1 << 18)`) for full-speed code execution from Flash, while **keeping L1 Data Cache disabled** (`SCB->CCR &= ~SCB_CCR_DC`). Every CPU frame write into external SDRAM goes straight to physical memory (`dsb` barrier before swap), preventing stale dirty cache lines from corrupting LTDC scanout or UI fills without per-frame cache-maintenance overhead.
- **5-Step JEDEC SDRAM Bring-Up (`Src/sdram.c`):** Configures `38` FMC GPIO pins (`AF12`, Very High Speed), sets `SDCR1`/`SDTR1` for `108 MHz` (`HCLK / 2`, `CAS = 2`), executes `Clock Enable -> 100 us delay -> Precharge All (PALL) -> 8x Auto-Refresh -> Load Mode Register (0x0220) -> Refresh Timer (1667)`, and verifies memory integrity across four distributed addresses (`SDRAM_Test()`) at boot before enabling LTDC.

---

## 4-Bit SDMMC1 SDHC Driver and FatFs Integration

- **Bare-Metal Card Enumeration (`Src/sdmmc.c`):** Boots `SDMMC1` in `< 400 kHz` open-drain identification mode (`CLKDIV = 118`), runs `CMD0 -> CMD8 (0x1AA, 2.7-3.6 V) -> ACMD41` (polling `OCR` busy bit and `CCS` bit 30 to distinguish **512-byte LBA block addressing** on SDHC/SDXC from byte addressing on SDSC), reads `CID`/`RCA` (`CMD2`/`CMD3`), selects the card (`CMD7`), negotiates a **4-bit wide bus (`ACMD6`)**, and switches `SDMMC_CLKCR` to **`48 MHz` Bypass Mode (`BYPASS = 1`, `WIDBUS = 01b`, `HWFC_EN = 1`)**.
- **Unrolled Multi-Block Streaming (`SDMMC_ReadMultiBlocks`):** Streams full `261,120-byte` (`510`-sector) RGB565 frames via `CMD18` (`READ_MULTIPLE_BLOCK`) using an `8x` loop-unrolled `SDMMC1->FIFO` drain (`RXFIFOHF` half-full flag = 8 words ready), followed by `CMD12` (`STOP_TRANSMISSION`) and `CMD13` card-state recovery on transient bus errors (up to `3` retries).
- **ChaN FatFs Bridge (`Src/diskio.c`, `Src/media_player.c`):** Connects `disk_initialize` and `disk_read` to ChaN FatFs (`FAT32`, read-only) and scans `/` for `.BIN` and `.RAW` files (`MediaPlayer_ScanVideos`), extracting filenames, byte sizes, and exact total frame counts (`fsize / 261120`) for the on-screen menu.

---

## LTDC Timing and VBlank Double Buffering

- **Rocktech `RK043FN48H` Timing (`Src/ltdc.c`):** `PLLSAI` generates a `9.6 MHz` pixel clock (`192 MHz / 5 / 4`). Timing registers (`SSCR`, `BPCR`, `AWCR`, `TWCR`) are programmed to `HSYNC = 41`, `HBP = 13`, `ActiveW = 480`, `HFP = 32` (`TotalW = 566`) and `VSYNC = 10`, `VBP = 2`, `ActiveH = 272`, `VFP = 2` (`TotalH = 286`), yielding:
  $$f_{\text{frame}} = \frac{9,600,000}{566 \times 286} \approx 59.3\text{--}60.0\text{ Hz}$$
- **Tear-Free Ping-Pong Swapping (`LTDC_SwapBuffers_VBlank`):** Two full RGB565 framebuffers reside in SDRAM (`FB0 = 0xC0000000`, `FB1 = 0xC0040000`). While `LTDC_Layer1` scans out the front buffer, `f_read()` fills the back buffer and overlays the HUD. `LTDC_SwapBuffers_VBlank()` writes the back-buffer pointer to `LTDC_Layer1->CFBAR`, sets **`LTDC->SRCR = LTDC_SRCR_VBR`** (Vertical Blanking Reload), and waits (with a bounded timeout guard) until hardware latches the shadow register at the end of active scanline `272` — preventing mid-frame pointer updates and eliminating screen tearing.

---

## Touch Controls and Fail-Safe SD Removal

| State | Physical & Touch Behavior (`Src/main.c`, `Src/media_player.c`, `Src/touchscreen.c`) |
| :--- | :--- |
| **File Browser Menu** | Lists detected `.BIN` / `.RAW` clips with size in MB. **Tap any row** on the FT5336 touchscreen to play immediately, **short-press `PI11`** to cycle selection, **hold `PI11 > 0.5 s`** to start, or leave idle for the **4-second auto-play countdown**. |
| **Active Playback & Seek** | Displays live `FPS` in the top-left corner, top control buttons **`<<` (`-2 s` / `120` frames)**, **`=` / `\|>` (`Pause / Resume`)**, **`>>` (`+2 s`)**, and **`EXIT`**, plus a bottom **`MM:SS / MM:SS` progress bar** supporting direct tap-to-scrub (aligned to `261,120-byte` frame boundaries via `f_lseek`). Loops seamlessly at EOF. |
| **Fail-Safe SD Card Removal** | Continuously checks the debounced slot-detect switch on **`PC13` (`SD_IsCardPresent()`)** and `f_read()` return codes—including while paused or browsing the menu. Pulling the SD card mid-playback closes the file cleanly and transitions immediately to an **8-bar color standby screen** without hanging or needing a hardware reset. Reinserting the card auto-remounts FAT32 and returns to the file menu. |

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
| **LTDC TFT (`480x272`)** | `R0..R7, G0..G7, B0..B7` | `PI15, PJ0..11, PJ13..15, PK0..2, PE4, PG12, PK4..6` | `PG12` = **`AF9`**, all other RGB pins = `AF14` |
| | `CLK, HSYNC, VSYNC, DE` | `PI14, PI10, PI9, PK7` | `AF14` (`~9.6 MHz` pixel clock) |
| | `LCD_DISP`, `LCD_BL_CTRL` | `PI12`, `PK3` | GPIO Output Push-Pull (sequenced after LTDC enable) |
| **SDMMC1 & Slot** | `D0..D3, CK, CMD` | `PC8..PC11, PC12, PD2` | `AF12`, internal pull-ups on `D0..D3` & `CMD`, `48 MHz` bypass |
| | `uSD_Detect` | `PC13` | GPIO Input Pull-Up (Active-Low when card inserted, `3x` debounce) |
| **FT5336 Touch** | `I2C3_SCL`, `I2C3_SDA` | `PH7`, `PH8` | `AF4` Open-Drain @ `400 kHz` (`TIMINGR = 0x10320F13`) |
| | `TS_INT` | `PI13` | `EXTI13` Falling-Edge hardware latch |
| **User Controls** | `B_USER`, `LD1` | `PI11`, `PI1` | `PI11` Input Pull-Down; `PI1` Green Status LED |

</details>

---

## Build, Flash, and Video Conversion

### 1. Build Firmware
Requires `arm-none-eabi-gcc` (from GNU Arm Embedded Toolchain or STM32CubeIDE):

```bash
git clone https://github.com/HuynhTran112/stm32f7-baremetal-tft-sdhc.git
cd stm32f7-baremetal-tft-sdhc

# Option A: GNU Make (Linux / macOS / Windows)
make -j8

# Option B: PowerShell (auto-detects arm-none-eabi-gcc on PATH or STM32CubeIDE)
.\build.ps1
```

### 2. Flash to STM32F746G-Discovery
```bash
STM32_Programmer_CLI -c port=SWD -w tft_video_f7.bin 0x08000000 -v -rst
# Or on Windows PowerShell:
.\build.ps1 -Action flash
```

### 3. Convert MP4 / AVI / GIF Clips for the MicroSD Card
Format an SDHC MicroSD card (`4 GB - 32 GB`) as **FAT32** (`32 KB` or `64 KB` allocation unit recommended) and convert clips into raw `480 x 272` Little-Endian RGB565 `.BIN` streams:

```bash
pip install opencv-python numpy
python tools/convert_video.py sample.mp4 car1.BIN --fps 60
```

Copy `.BIN` or `.RAW` files to the root directory of the MicroSD card and insert it into the board — the player automatically detects card insertion from the standby screen and opens the file menu.

---

## Project Structure

```text
stm32f7-baremetal-tft-sdhc/
├── Inc/
│   ├── reg.h                   # Direct memory-mapped register structs & bitmasks (RM0385)
│   ├── sys_clock.h             # 216 MHz Over-Drive PLL, PLLSAI & SysTick API
│   ├── sdram.h                 # External 8 MB FMC SDRAM map (FB0: 0xC0000000, FB1: 0xC0040000)
│   ├── ltdc.h                  # 480x272 timing & VBlank double-buffer swap interface
│   ├── dma2d.h                 # Chrom-ART 2D fill/copy primitives for UI chrome & standby bars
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
│   └── media_player.c          # File browser, 60 FPS VBlank playback, seek bar & standby screen
├── Startup/
│   └── startup_stm32f746nghx.s # Cortex-M7 vector table & Reset_Handler (.data / .bss init)
├── tools/
│   └── convert_video.py        # OpenCV RGB565 480x272 raw stream transcoder
├── docs/                       # Detailed register-level notes (SDMMC/FatFs, LTDC/SDRAM, video prep)
├── img/                        # Light & Dark architecture SVGs
├── STM32F746NGHX_FLASH.ld      # Flash (1 MB) & SRAM (320 KB) GCC linker script
├── Makefile                    # Cross-platform GNU Make build
├── build.ps1                   # Windows PowerShell build & ST-LINK flash script
└── README.md
```

---

## Design Scope and Honest Tradeoffs

- **Direct Frame Streaming vs `DMA2D`:** Decoded RGB565 video frames (`261,120 B`) stream straight from `f_read()` (`SDMMC1->FIFO`) into the SDRAM back buffer without passing through `DMA2D`. `DMA2D` (`DMA2D_FillRect` in Register-to-Memory mode) is used solely to draw solid-color UI chrome (menu cards, top toolbar buttons, bottom seek bar, and the 8-bar standby screen).
- **CPU-Polled `SDMMC1` FIFO:** `SDMMC_ReadMultiBlocks()` drains `SDMMC1->FIFO` on the Cortex-M7 core using an `8x` unrolled loop rather than `DMA2_Stream3`. Because the `216 MHz` CPU drains the `48 MHz` 4-bit SD bus at `~18 MB/s` (`~14 ms` per `255 KB` frame), it comfortably meets the `16.67 ms` (`60 FPS`) VBlank budget while keeping the driver deterministic and free of DMA/cache coherency edge cases.
- **Read-Only Playback Filesystem:** `disk_write()` intentionally returns `RES_WRPRT` so an unexpected power loss or hot card pull can never corrupt the FAT allocation table on the MicroSD card.
- **Pre-Converted RGB565 Streams:** Clips are transcoded offline to `480 x 272` RGB565 by `tools/convert_video.py`; on-device container demuxing and H.264/MJPEG decompression are outside the scope of this bare-metal build.

---

## Author

- **Trần Huỳnh** — Bachelor of Engineering in Computer Engineering Technology, Ho Chi Minh City University of Technology and Education (HCMUTE)
- **Email:** [huynhtran30112004@gmail.com](mailto:huynhtran30112004@gmail.com)
- **GitHub:** [github.com/HuynhTran112](https://github.com/HuynhTran112)
