/**
 * @file main.c
 * @brief Diem vao chinh cua he thong Bare-Metal Media Streamer quan ly tap tin FAT32 tren STM32F746G-DISCO
 */

#include "reg.h"
#include "sys_clock.h"
#include "sdram.h"
#include "ltdc.h"
#include "dma2d.h"
#include "sdmmc.h"
#include "media_player.h"
#include "touchscreen.h"

int main(void)
{
    /* 0. Bat sang Green LED1 (PI1) bao hieu chip dang chay */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOIEN;
    (void)RCC->AHB1ENR;
    GPIOI->MODER &= ~((3U << 22) | (3U << 2));
    GPIOI->MODER |=  (1U << 2);  /* PI1 = Output */
    GPIOI->PUPDR &= ~(3U << 22);
    GPIOI->PUPDR |=  (2U << 22); /* PI11 = Pull-Down (chong nhieu) */
    GPIOI->BSRR   =  (1U << 1);  /* Sang Green LED */

    /* 1. Khoi tao xung nhip 216 MHz va I-Cache */
    SysClock_Init();

    /* 2. Khoi tao bo nho ngoai FMC SDRAM 8 MB */
    SDRAM_Init();
    if (!SDRAM_Test())
    {
        while (1) { GPIOI->ODR ^= (1U << 1); Delay_ms(100); }
    }

    /* 3. Khoi tao bo tang toc do hoa DMA2D */
    DMA2D_Init();

    /* 4. Khoi tao bo dieu khien hien thi LTDC 480x272 @ 60 FPS */
    LTDC_Init();

    /* 5. Khoi tao cam ung dien dung FT5336 qua I2C3 */
    Touch_Init();

    /* Khoi tao man hinh den khoi dong */
    DMA2D_FillRect(LCD_FRAMEBUFFER_0, 0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);

    /* Vong lap chinh quan ly phat Video va Menu */
    while (1)
    {
        /* 6. Neu chua co the nho: chuyen ngay sang man hinh cho nhieu mau */
        if (!SD_IsCardPresent())
        {
            MediaPlayer_RunGraphicsDemo();
            continue;
        }

        /* 7. Mount he thong tap tin FAT32 tu the MicroSD */
        if (MediaPlayer_Init_FAT() != 0)
        {
            Delay_ms(80);
            if (MediaPlayer_Init_FAT() != 0)
            {
                MediaPlayer_RunGraphicsDemo();
                continue;
            }
        }

        /* 8. Quet danh sach cac file video (.BIN / .RAW) trong the */
        VideoFileInfo_t video_list[MAX_VIDEO_FILES];
        uint8_t video_count = MediaPlayer_ScanVideos(video_list, MAX_VIDEO_FILES);

        if (video_count > 0)
        {
            while (1)
            {
                /* Hien thi Menu chon file video */
                uint8_t chosen_idx = MediaPlayer_SelectVideoUI(video_list, video_count);
                if (chosen_idx == 0xFE || !SD_IsCardPresent())
                {
                    /* The SD bi rut ra -> ve man hinh nhieu mau ngay lap tuc */
                    break;
                }

                /* Phat video duoc chon o 60 FPS */
                MediaPlayer_PlayFile(video_list[chosen_idx].filename);

                if (!SD_IsCardPresent())
                {
                    break;
                }
            }
        }
        else
        {
            /* Khong co file video: ve man hinh cho */
            MediaPlayer_RunGraphicsDemo();
        }

        Delay_ms(50);
    }

    return 0;
}
