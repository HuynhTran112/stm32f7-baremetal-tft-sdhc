# STM32F746 Bare-Metal Video Player & SDHC Subsystem

Register-level RGB565 video player and FAT32 storage driver for the **STM32F746G-Discovery**, written in bare-metal C directly against **RM0385** registers without ST HAL or LL libraries.

It streams uncompressed `480 x 272` frames from a MicroSD SDHC card into external `8 MB` SDRAM at ~`60 FPS`, locks buffer swaps to LTDC vertical blanking (`LTDC_SRCR_VBR`) to prevent tearing, provides `FT5336` capacitive touch playback controls, and handles hot SD card removal by dropping cleanly to a color-bar standby screen without a hardware reset.

## Hardware Demo

<p align="center">
  <a href="https://www.youtube.com/watch?v=ZdNipP22rUw" target="_blank" rel="noopener noreferrer">
    <img src="https://img.youtube.com/vi/ZdNipP22rUw/hqdefault.jpg" alt="STM32F746 Bare-Metal 60 FPS Video Player Demo" width="68%">
  </a>
  <br>
  <a href="https://www.youtube.com/watch?v=ZdNipP22rUw">Watch hardware demo on YouTube</a>
</p>

## Architecture & Key Register Decisions

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="img/arch_tft_pipeline_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="img/arch_tft_pipeline_light.svg">
    <img alt="STM32F746 Bare-Metal Video and SDHC Architecture" src="img/arch_tft_pipeline_light.svg" width="100%">
  </picture>
</p>

- **216 MHz Over-Drive & Cache Coherency (`Src/sys_clock.c`):** Runs from the `25 MHz` HSE crystal (`PLLM = 25, PLLN = 432, PLLP = 2, PLLQ = 9`) after completing the `PWR` Over-Drive handshake (`ODEN`/`ODSWEN`) and configuring `7` Flash wait states + ART Accelerator. Cortex-M7 **I-Cache** and branch prediction are enabled, while **D-Cache is kept off** (`SCB->CCR &= ~SCB_CCR_DC`) so CPU frame reads and bitmap font writes go straight to physical SDRAM without dirty cache-line artifacts on LTDC scanout.
- **8 MB External FMC SDRAM (`Src/sdram.c`):** The on-board Micron `MT48LC4M32B2B5-6A` is a `128 Mbit` (`4M x 32-bit`) IC with only `D0..D15` routed on the Discovery PCB (UM1907 Section 6.5), yielding `8 MB` usable at `0xC0000000` (`108 MHz`, `CAS = 2`, 5-step JEDEC init + 4-point boot self-test). Two full `261,120-byte` RGB565 framebuffers sit at `0xC0000000` (`FB0`) and `0xC0040000` (`FB1`).
- **4-Bit 48 MHz SDMMC1 + FatFs (`Src/sdmmc.c`, `Src/diskio.c`):** Enumerates SDHC LBA addressing (`CCS = 1` in `ACMD41`) at `< 400 kHz`, switches to a 4-bit bus (`ACMD6`), and enables clock-divider bypass (`BYPASS = 1` off `48 MHz` `PLL48CLK`). Each `261,120-byte` frame equals `510` exact sectors (`CMD18` multi-block burst + `CMD12` stop), drained via an `8x` unrolled `SDMMC1->FIFO` loop at ~`18 MB/s` (~`14 ms`/frame). `disk_write()` returns `RES_WRPRT` so hot card pulls cannot corrupt the FAT table.
- **59.3 Hz VBlank Double Buffering (`Src/ltdc.c`):** `PLLSAI` supplies a `9.60 MHz` pixel clock across a `566 x 286` total scan window (`480 x 272` active), giving `9.6 MHz / (566 * 286) = 59.30 Hz` (`16.86 ms`/frame). `LTDC_SwapBuffers_VBlank()` writes the back-buffer address to `LTDC_Layer1->CFBAR`, sets `LTDC_SRCR_VBR`, and waits for the shadow reload at the end of line `272`. Video frames stream directly from `f_read()` into SDRAM without touching `DMA2D`; `DMA2D_FillRect()` (Register-to-Memory) is only used to draw solid UI bars and standby color bars.
- **Touch Controls & Fail-Safe SD Removal (`Src/touchscreen.c`, `Src/media_player.c`):** Drives the `FT5336` touch IC over `I2C3` (`400 kHz`) and latches `PI13` falling edges in `EXTI->PR` (`EXTI13`) so brief taps are caught even during `14 ms` SD bursts. Supports tap-to-play file browsing (`4 s` auto-play, `PI11` button fallback), `-2s` / `Pause` / `+2s` / `EXIT` toolbar buttons, and a frame-aligned scrubbable seek bar. Polling the debounced slot switch on `PC13` (`SD_IsCardPresent()`) detects mid-playback card removal, closes the file handle, and switches immediately to an 8-bar standby screen until a card is reinserted.

## Pinout

<details>
<summary>STM32F746G-Discovery On-Board Pin Map (UM1907 &amp; RM0385)</summary>

| Subsystem | Signals | STM32F746NG Pins | Notes |
| :--- | :--- | :--- | :--- |
| **FMC SDRAM** | `D0..15`, `A0..11`, `BA0..1`, Ctrl | `PD, PE, PF, PG, PH3/5, PC3` | `38` pins on `AF12` (`16-bit` @ `108 MHz`) |
| **LTDC Display** | `R0..7, G0..7, B0..7, CLK, H/VSYNC, DE` | `PE4, PG12, PI9..10/14..15, PJ, PK` | `PG12` = `AF9`; all others = `AF14`; `PI12` DISP, `PK3` BL |
| **SDMMC1 & Slot** | `D0..3, CK, CMD`, `uSD_Detect` | `PC8..12, PD2`, `PC13` | `AF12` (`48 MHz` bypass); `PC13` active-low input (`3x` debounce) |
| **FT5336 Touch** | `SCL, SDA, TS_INT` | `PH7, PH8, PI13` | `I2C3` `AF4` open-drain @ `400 kHz`; `PI13` -> `EXTI13` |
| **Button & LED** | `B_USER`, `LD1` | `PI11`, `PI1` | `PI11` pull-down input; `PI1` status LED |

</details>

## Build, Flash & Video Prep

Requires `arm-none-eabi-gcc` (on `PATH` or inside STM32CubeIDE) and `STM32_Programmer_CLI` for flashing.

```bash
# 1. Build firmware
make -j8                                  # Or on Windows PowerShell: .\build.ps1

# 2. Flash to STM32F746G-Discovery
STM32_Programmer_CLI -c port=SWD -w tft_video_f7.bin 0x08000000 -v -rst   # Or: .\build.ps1 -Action flash

# 3. Transcode MP4 / AVI / GIF clip to raw 480x272 RGB565 (.BIN) for a FAT32 SDHC card
pip install opencv-python numpy
python tools/convert_video.py sample.mp4 car1.BIN --fps 60
```

## Repository Layout

```text
├── Inc/                        # RM0385 register map (reg.h), drivers & FatFs headers
├── Src/
│   ├── main.c                  # Boot sequence & SD card hot-plug loop
│   ├── sys_clock.c             # 216 MHz Over-Drive PLL, PLLSAI (9.6 MHz) & I-Cache setup
│   ├── sdram.c                 # 5-step JEDEC SDRAM init (108 MHz) & memory self-test
│   ├── ltdc.c                  # RK043FN48H timing setup & VBR vertical-blanking buffer swap
│   ├── dma2d.c                 # Register-to-Memory FillRect for UI chrome & standby bars
│   ├── sdmmc.c                 # 4-bit 48 MHz SDHC driver, 8x unrolled CMD18 FIFO read, PC13 detect
│   ├── touchscreen.c           # Bare-metal I2C3 400 kHz FT5336 driver & EXTI13 tap latch
│   ├── diskio.c, ff.c          # Read-only SDMMC1 bridge & ChaN FatFs FAT32 driver
│   └── media_player.c          # Directory scan, touch playback HUD, seek bar & standby screen
├── Startup/startup_stm32f746nghx.s
├── STM32F746NGHX_FLASH.ld      # Flash (1 MB) & SRAM (320 KB) linker script
├── tools/convert_video.py      # OpenCV 480x272 RGB565 converter
├── docs/                       # Detailed register & timing notes
└── Makefile, build.ps1
```
