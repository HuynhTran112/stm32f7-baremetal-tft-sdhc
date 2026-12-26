# Bare-Metal Build & Flash Script for STM32F746G-Discovery
param (
    [ValidateSet("all", "clean", "flash")]
    [string]$Action = "all"
)

$ErrorActionPreference = "Stop"
$projDir = $PSScriptRoot

function Find-Tool([string]$exeName, [string[]]$searchGlobs) {
    $cmd = Get-Command $exeName -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($g in $searchGlobs) {
        $hit = Get-Item -Path (Join-Path $g $exeName) -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    throw "Required tool '$exeName' not found on PATH or in STM32CubeIDE."
}

if ($Action -eq "clean") {
    Get-ChildItem -Path $projDir -Recurse -Include "*.o", "*.d" | Remove-Item -Force -ErrorAction SilentlyContinue
    Remove-Item "$projDir\*.elf", "$projDir\*.hex", "$projDir\*.bin", "$projDir\*.map" -ErrorAction SilentlyContinue
    Write-Host "Clean completed."
    exit 0
}

$gccGlobs = @(
    "C:\ST\STM32CubeIDE*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32*\tools\bin",
    "D:\STM32CubeIDE*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32*\tools\bin"
)
$progGlobs = @(
    "C:\Program Files\STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin",
    "C:\ST\STM32CubeIDE*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer*\tools\bin",
    "D:\STM32CubeIDE*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer*\tools\bin"
)

$gcc     = Find-Tool "arm-none-eabi-gcc.exe" $gccGlobs
$objcopy = Find-Tool "arm-none-eabi-objcopy.exe" $gccGlobs
$size    = Find-Tool "arm-none-eabi-size.exe" $gccGlobs

$cflags = @(
    "-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-sp-d16", "-mfloat-abi=hard",
    "-I$projDir\Inc", "-O2", "-Wall", "-fdata-sections", "-ffunction-sections"
)

$srcs = @(
    "Src/main.c",
    "Src/sys_clock.c",
    "Src/sdram.c",
    "Src/ltdc.c",
    "Src/dma2d.c",
    "Src/sdmmc.c",
    "Src/diskio.c",
    "Src/ff.c",
    "Src/touchscreen.c",
    "Src/media_player.c"
)

$objs = @()
Write-Host "Compiling C sources..."
foreach ($src in $srcs) {
    $fullSrc = Join-Path $projDir $src
    $fullObj = $fullSrc -replace "\.c$", ".o"
    & $gcc $cflags -c $fullSrc -o $fullObj
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $src" }
    $objs += $fullObj
}

$startupSrc = Join-Path $projDir "Startup/startup_stm32f746nghx.s"
$startupObj = Join-Path $projDir "Startup/startup_stm32f746nghx.o"
& $gcc -mcpu=cortex-m7 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard -x assembler-with-cpp -c $startupSrc -o $startupObj
if ($LASTEXITCODE -ne 0) { throw "Startup assembly failed." }
$objs += $startupObj

$ld  = Join-Path $projDir "STM32F746NGHX_FLASH.ld"
$elf = Join-Path $projDir "tft_video_f7.elf"
$hex = Join-Path $projDir "tft_video_f7.hex"
$bin = Join-Path $projDir "tft_video_f7.bin"
$map = Join-Path $projDir "tft_video_f7.map"

Write-Host "Linking..."
& $gcc -mcpu=cortex-m7 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard "-T$ld" "-Wl,-Map=$map,--cref" "-Wl,--gc-sections" $objs -o $elf
if ($LASTEXITCODE -ne 0) { throw "Link failed." }

& $size $elf
& $objcopy -O ihex $elf $hex
& $objcopy -O binary -S $elf $bin
Write-Host "Build succeeded: tft_video_f7.bin and tft_video_f7.hex generated."

if ($Action -eq "flash") {
    $stlink = Find-Tool "STM32_Programmer_CLI.exe" $progGlobs
    & $stlink -c port=SWD mode=UR -w $hex -v -rst
}
