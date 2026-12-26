/**
 * @file media_player.c
 * @brief Bare-metal 60 FPS RGB565 media streamer, FAT32 directory scanner, touch UI controls, and fail-safe SD removal standby handler.
 */

#include "media_player.h"
#include "sdram.h"
#include "ltdc.h"
#include "dma2d.h"
#include "sys_clock.h"
#include "reg.h"
#include "font8x8.h"
#include "touchscreen.h"
#include "sdmmc.h"
#include <string.h>

static FATFS s_fs;
static FIL   s_fil;
static DWORD s_clmt[512]; /* Fast Seek Cluster Link Map Table (Đối chiếu: Mục 5.10) */
static uint8_t s_current_buffer_idx = 0;

/* Khai báo trước các hàm phụ trợ hiển thị chữ (định nghĩa chi tiết ở cuối file) */
static void uint_to_str(uint32_t val, char *buf);
void LCD_DrawChar(uint32_t fb_addr, uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg);
void LCD_DrawString(uint32_t fb_addr, uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);

uint8_t MediaPlayer_Init_FAT(void)
{
    /* 1. Xoa sach 2 Framebuffer trong SDRAM ve mau den */
    LCD_Clear(LCD_FRAMEBUFFER_0, COLOR_BLACK);
    LCD_Clear(LCD_FRAMEBUFFER_1, COLOR_BLACK);
    LTDC_SetAddress(LCD_FRAMEBUFFER_0);
    s_current_buffer_idx = 0;

    /* 2. Cau hinh chan nut nhan User Button (PI11) */
    RCC->AHB1ENR |= (1U << 8);
    (void)RCC->AHB1ENR;
    GPIOI->MODER &= ~(3U << (11 * 2));
    GPIOI->PUPDR &= ~(3U << (11 * 2));
    GPIOI->PUPDR |=  (2U << (11 * 2));

    /* Unmount cu neu co de lam sach trang thai */
    f_mount(0, "", 0);

    /* 3. Mount he thong tap tin FAT32 */
    FRESULT res = f_mount(&s_fs, "", 1);
    if (res == FR_OK)
    {
        return 0; /* Thành công */
    }
    return (uint8_t)res; /* Lỗi Mount thẻ */
}

uint8_t MediaPlayer_ScanVideos(VideoFileInfo_t *file_list, uint8_t max_files)
{
    DIR dir;
    FILINFO fno;
    uint8_t count = 0;

    FRESULT res = f_opendir(&dir, "/");
    if (res != FR_OK) return 0;

    while (count < max_files)
    {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == 0) break; /* Hết file */

        if (fno.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;

        /* Kiểm tra đuôi file .BIN hoặc .RAW */
        char *dot = strrchr(fno.fname, '.');
        if (dot != NULL)
        {
            if (strcasecmp(dot, ".BIN") == 0 || strcasecmp(dot, ".RAW") == 0)
            {
                strncpy(file_list[count].filename, fno.fname, 15);
                file_list[count].filename[15] = '\0';
                file_list[count].size_bytes = (uint32_t)fno.fsize;
                file_list[count].total_frames = (uint32_t)fno.fsize / LCD_FRAME_SIZE;
                count++;
            }
        }
    }

    f_closedir(&dir);
    return count;
}

uint8_t MediaPlayer_SelectVideoUI(VideoFileInfo_t *files, uint8_t file_count)
{
    if (file_count == 0) return 0;

    uint32_t fb = LCD_FRAMEBUFFER_0;
    uint16_t tx = 0, ty = 0;

    /* 1. Nen Menu basic: Toan man hinh mau den */
    DMA2D_FillRect(fb, 0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);

    /* 2. Header toi gian: Chi ghi duy nhat chu MENU */
    LCD_DrawString(fb, 224, 14, "MENU", COLOR_WHITE, COLOR_BLACK);
    DMA2D_FillRect(fb, 20, 36, LCD_WIDTH - 40, 1, 0x4A69);

    /* 3. Danh sach file video: Don gian hoa, chi gom Ten file + Kich thuoc */
    uint8_t display_count = (file_count > 4) ? 4 : file_count;
    uint16_t spacing = 8;
    uint16_t start_y = 44;
    uint16_t item_h = (220 / display_count) - spacing;

    for (uint8_t i = 0; i < display_count; i++)
    {
        uint16_t card_y = start_y + i * (item_h + spacing);

        /* Khung the don gian, mau tram basic */
        DMA2D_FillRect(fb, 20, card_y, LCD_WIDTH - 40, item_h, 0x18E3);
        DMA2D_FillRect(fb, 20, card_y, LCD_WIDTH - 40, 1, 0x39E7);
        DMA2D_FillRect(fb, 20, card_y + item_h - 1, LCD_WIDTH - 40, 1, 0x39E7);

        uint16_t text_y = card_y + (item_h - 8) / 2;

        /* Ten tap tin */
        LCD_DrawString(fb, 36, text_y, files[i].filename, COLOR_WHITE, 0x18E3);

        /* Kich thuoc tap tin (MB) */
        uint32_t mb = files[i].size_bytes / (1024 * 1024);
        uint32_t dec_mb = ((files[i].size_bytes % (1024 * 1024)) * 10) / (1024 * 1024);
        char sz_str[24], mb_buf[8], dec_buf[4];
        uint_to_str(mb, mb_buf);
        uint_to_str(dec_mb, dec_buf);
        strcpy(sz_str, mb_buf);
        strcat(sz_str, ".");
        strcat(sz_str, dec_buf);
        strcat(sz_str, " MB");
        LCD_DrawString(fb, 360, text_y, sz_str, COLOR_CYAN, 0x18E3);
    }

    LTDC_SetAddress(fb);

    /* Vong lap nhan dien cham va kiem tra the nho */
    while (1)
    {
        /* Kiem tra neu the nho bi rut ra -> thoat ve man hinh cho nhieu mau */
        if (!SD_IsCardPresent())
        {
            return 0xFE;
        }

        if (Touch_IsPressed() && Touch_Read(&tx, &ty))
        {
            if (ty >= start_y)
            {
                for (uint8_t i = 0; i < display_count; i++)
                {
                    uint16_t top_bound = start_y + i * (item_h + spacing);
                    uint16_t bot_bound = (i == display_count - 1) ? LCD_HEIGHT : (top_bound + item_h + spacing);

                    if (ty >= top_bound && ty < bot_bound)
                    {
                        /* Phan hoi truc quan: Sang trang Card ngay lap tuc */
                        DMA2D_FillRect(fb, 20, top_bound, LCD_WIDTH - 40, item_h, COLOR_WHITE);
                        uint16_t text_y = top_bound + (item_h - 8) / 2;
                        LCD_DrawString(fb, 36, text_y, files[i].filename, COLOR_BLACK, COLOR_WHITE);

                        Delay_ms(100);

                        /* Cho den khi nguoi dung nhac tay hoan toan khoi man hinh */
                        while (Touch_IsPressed() || Touch_Read(&tx, &ty))
                        {
                            Delay_ms(10);
                        }
                        Delay_ms(60);

                        return i;
                    }
                }
            }
        }

        /* User Button (PI11) fallback */
        if (GPIOI->IDR & (1U << 11))
        {
            while (GPIOI->IDR & (1U << 11));
            Delay_ms(100);
            return 0;
        }

        Delay_ms(10);
    }
}

void MediaPlayer_PlayFile(const char *filename)
{
    /* 1. Dong file cu neu con mo */
    f_close(&s_fil);

    /* 2. Mo tap tin video tu the nho */
    FRESULT res = f_open(&s_fil, filename, FA_READ);
    if (res != FR_OK)
    {
        SDMMC_Init();
        f_mount(&s_fs, "", 1);
        res = f_open(&s_fil, filename, FA_READ);
    }
    if (res != FR_OK)
    {
        char err_msg[64], err_code[8];
        uint_to_str((uint32_t)res, err_code);
        strcpy(err_msg, "F_OPEN FAILED: ");
        strcat(err_msg, filename);
        strcat(err_msg, " ERR=");
        strcat(err_msg, err_code);
        DMA2D_FillRect(LCD_FRAMEBUFFER_0, 0, 0, LCD_WIDTH, 40, COLOR_RED);
        LCD_DrawString(LCD_FRAMEBUFFER_0, 10, 14, err_msg, COLOR_WHITE, COLOR_RED);
        Delay_ms(2000);
        return;
    }

    /* 3. Kich hoat Fast Seek (CLMT) de triet tieu hoan toan do tre phan manh cluster */
    s_fil.cltbl = s_clmt;
    s_clmt[0] = sizeof(s_clmt) / sizeof(s_clmt[0]);
    f_lseek(&s_fil, CREATE_LINKMAP);
    f_lseek(&s_fil, 0);

    uint8_t is_paused = 0;
    uint8_t need_read_frame = 1;
    uint32_t total_frames = (s_fil.fsize > 0) ? (s_fil.fsize / LCD_FRAME_SIZE) : 0;
    uint16_t tx = 0, ty = 0;

    /* Bien do FPS thuc te */
    uint32_t frame_count = 0;
    uint32_t last_fps_time = 0; /* Khoi tao 0 de dong bo moc do ngay khi frame dau tien hien thi */
    uint32_t current_fps = 60;

    while (1)
    {
        uint32_t frame_start = Get_Tick_ms();
        /* Kiem tra neu the nho bi rut ra trong khi phat */
        if (!SD_IsCardPresent())
        {
            f_close(&s_fil);
            return;
        }
        uint32_t back_buffer = (s_current_buffer_idx == 0) ? LCD_FRAMEBUFFER_1 : LCD_FRAMEBUFFER_0;
        UINT bytes_read = 0;

        /* Nut User Button (PI11) -> Thoat ve Menu ngay lap tuc */
        if (GPIOI->IDR & (1U << 11))
        {
            Delay_ms(30);
            if (GPIOI->IDR & (1U << 11))
            {
                while (GPIOI->IDR & (1U << 11));
                Delay_ms(100);
                break;
            }
        }

        /* 1. Doc 1 frame video tu SD Card */
        if (!is_paused || need_read_frame)
        {
            res = f_read(&s_fil, (void *)back_buffer, LCD_FRAME_SIZE, &bytes_read);
            if (res != FR_OK)
            {
                f_close(&s_fil);
                return;
            }
            else if (bytes_read < LCD_FRAME_SIZE)
            {
                /* Het video: Tua lai tu dau va nap frame 0 de lap lai lien tuc */
                f_lseek(&s_fil, 0);
                res = f_read(&s_fil, (void *)back_buffer, LCD_FRAME_SIZE, &bytes_read);
                if (res != FR_OK || bytes_read < LCD_FRAME_SIZE)
                {
                    f_close(&s_fil);
                    return;
                }
            }
            need_read_frame = 0;

            /* Tinh toan FPS thuc te */
            if (last_fps_time == 0)
            {
                last_fps_time = 0;
                frame_count = 0;
            }
            else
            {
                frame_count++;
                uint32_t now = Get_Tick_ms();
                if (now - last_fps_time >= 500)
                {
                    current_fps = (frame_count * 1000UL) / (now - last_fps_time);
                    frame_count = 0;
                    last_fps_time = now;
                }
            }
        }

        /* 2. Thanh cong cu tren cung (Top Toolbar: Y: 0..40) */
        DMA2D_FillRect(back_buffer, 0, 0, LCD_WIDTH, 40, COLOR_BLACK);
        DMA2D_FillRect(back_buffer, 0, 39, LCD_WIDTH, 1, 0x3186);

        /* FPS chu trang o goc tren ben trai, trong suot khong tao khoi nen (bg = 0x0001) */
        char fps_str[16], fps_num[8];
        uint_to_str(current_fps, fps_num);
        strcpy(fps_str, "FPS: ");
        strcat(fps_str, fps_num);
        LCD_DrawString(back_buffer, 12, 16, fps_str, COLOR_WHITE, 0x0001);

        /* Nut [ << ] Tua lui 2s (X: 95..165, Y: 4..35) */
        DMA2D_FillRect(back_buffer, 95, 4, 70, 32, 0x18E3);
        DMA2D_FillRect(back_buffer, 95, 4, 70, 1, 0x4A69);
        DMA2D_FillRect(back_buffer, 95, 35, 70, 1, 0x4A69);
        LCD_DrawString(back_buffer, 122, 16, "<<", COLOR_WHITE, 0x18E3);

        /* Nut [ = ] / [ |> ] Toggle Play/Pause (X: 185..255, Y: 4..35) */
        if (!is_paused)
        {
            /* Dang phat -> hien thi "=" (tiep theo se pause) */
            DMA2D_FillRect(back_buffer, 185, 4, 70, 32, 0x18E3);
            DMA2D_FillRect(back_buffer, 185, 4, 70, 1, 0x4A69);
            DMA2D_FillRect(back_buffer, 185, 35, 70, 1, 0x4A69);
            LCD_DrawString(back_buffer, 216, 16, "=", COLOR_WHITE, 0x18E3);
        }
        else
        {
            /* Dang dung -> hien thi "|>" (tiep theo la resume) */
            DMA2D_FillRect(back_buffer, 185, 4, 70, 32, 0x03E0);
            DMA2D_FillRect(back_buffer, 185, 4, 70, 1, COLOR_GREEN);
            DMA2D_FillRect(back_buffer, 185, 35, 70, 1, COLOR_GREEN);
            LCD_DrawString(back_buffer, 212, 16, "|>", COLOR_WHITE, 0x03E0);
        }

        /* Nut [ >> ] Tua toi 2s (X: 275..345, Y: 4..35) */
        DMA2D_FillRect(back_buffer, 275, 4, 70, 32, 0x18E3);
        DMA2D_FillRect(back_buffer, 275, 4, 70, 1, 0x4A69);
        DMA2D_FillRect(back_buffer, 275, 35, 70, 1, 0x4A69);
        LCD_DrawString(back_buffer, 302, 16, ">>", COLOR_WHITE, 0x18E3);

        /* Nut [ EXIT ] (X: 365..465, Y: 4..35) */
        DMA2D_FillRect(back_buffer, 365, 4, 100, 32, 0x8800);
        DMA2D_FillRect(back_buffer, 365, 4, 100, 1, COLOR_RED);
        DMA2D_FillRect(back_buffer, 365, 35, 100, 1, COLOR_RED);
        LCD_DrawString(back_buffer, 399, 16, "EXIT", COLOR_WHITE, 0x8800);

        /* 3. Bottom Seek Bar & Thoi luong Video (Y: 236..271) */
        DMA2D_FillRect(back_buffer, 0, 236, LCD_WIDTH, 36, COLOR_BLACK);
        DMA2D_FillRect(back_buffer, 0, 236, LCD_WIDTH, 1, 0x3186);

        /* Track Seek Bar (X: 12..468, Y: 243, H: 6) */
        DMA2D_FillRect(back_buffer, 12, 243, 456, 6, 0x2124);

        uint32_t cur_fptr = s_fil.fptr;
        uint32_t prog_w = 0;
        if (s_fil.fsize > 0)
        {
            prog_w = ((uint64_t)cur_fptr * 456ULL) / s_fil.fsize;
            if (prog_w > 456) prog_w = 456;
        }
        if (prog_w > 0)
        {
            DMA2D_FillRect(back_buffer, 12, 243, (uint16_t)prog_w, 6, COLOR_CYAN);
        }

        /* Seeker knob */
        uint16_t knob_x = 12 + (uint16_t)prog_w;
        if (knob_x < 15) knob_x = 15;
        if (knob_x > 465) knob_x = 465;
        DMA2D_FillRect(back_buffer, knob_x - 3, 240, 6, 12, COLOR_WHITE);

        /* Thoi luong Video o 40 FPS: MM:SS / MM:SS */
        uint32_t cur_frame = (cur_fptr >= LCD_FRAME_SIZE) ? ((cur_fptr - LCD_FRAME_SIZE) / LCD_FRAME_SIZE) : 0;
        uint32_t cur_sec = (total_frames > 0) ? (cur_frame / 60) : 0;
        uint32_t tot_sec = (total_frames > 0) ? (total_frames / 60) : 0;
        if (cur_sec > tot_sec) cur_sec = tot_sec;

        char time_str[24];
        char cm_buf[4], cs_buf[4], tm_buf[4], ts_buf[4];
        uint_to_str(cur_sec / 60, cm_buf);
        uint_to_str(cur_sec % 60, cs_buf);
        uint_to_str(tot_sec / 60, tm_buf);
        uint_to_str(tot_sec % 60, ts_buf);

        time_str[0] = 0;
        if (cur_sec / 60 < 10) strcat(time_str, "0");
        strcat(time_str, cm_buf);
        strcat(time_str, ":");
        if (cur_sec % 60 < 10) strcat(time_str, "0");
        strcat(time_str, cs_buf);
        strcat(time_str, " / ");
        if (tot_sec / 60 < 10) strcat(time_str, "0");
        strcat(time_str, tm_buf);
        strcat(time_str, ":");
        if (tot_sec % 60 < 10) strcat(time_str, "0");
        strcat(time_str, ts_buf);

        /* Can giua thoi luong video o X = 188, Y = 254 (13 ky tu x 8 = 104 px) */
        LCD_DrawString(back_buffer, 188, 254, time_str, COLOR_WHITE, COLOR_BLACK);

        /* 4. Khung thong bao khi Tam dung */
        if (is_paused)
        {
            DMA2D_FillRect(back_buffer, 190, 115, 100, 34, COLOR_BLACK);
            DMA2D_FillRect(back_buffer, 190, 115, 100, 1, COLOR_WHITE);
            DMA2D_FillRect(back_buffer, 190, 148, 100, 1, COLOR_WHITE);
            DMA2D_FillRect(back_buffer, 190, 115, 1, 34, COLOR_WHITE);
            DMA2D_FillRect(back_buffer, 289, 115, 1, 34, COLOR_WHITE);
            LCD_DrawString(back_buffer, 216, 128, "PAUSED", COLOR_YELLOW, COLOR_BLACK);
        }

        /* Dong bo D-Cache */
        __asm volatile ("dsb 0xF" ::: "memory");

        /* Hoan doi Framebuffer tai VSYNC */
        LTDC_SwapBuffers_VBlank(back_buffer);
        s_current_buffer_idx = 1 - s_current_buffer_idx;

        /* Neu dang Pause: dung im hoan toan tai frame nay, KHONG hoan doi buffer de triet tieu giat hinh */
        if (is_paused)
        {
            while (is_paused)
            {
                /* Kiem tra neu the nho bi rut ra khi dang pause */
                if (!SD_IsCardPresent())
                {
                    f_close(&s_fil);
                    return;
                }
                /* Nut User Button (PI11) -> Thoat */
                if (GPIOI->IDR & (1U << 11))
                {
                    Delay_ms(30);
                    if (GPIOI->IDR & (1U << 11))
                    {
                        while (GPIOI->IDR & (1U << 11));
                        f_close(&s_fil);
                        return;
                    }
                }

                if (Touch_IsPressed() && Touch_Read(&tx, &ty))
                {
                    if (ty <= 45)
                    {
                        /* Nut [ << ] Tua lui 2s khi pause */
                        if (tx >= 85 && tx < 175)
                        {
                            uint32_t step = 120UL * LCD_FRAME_SIZE;
                            uint32_t cur = s_fil.fptr;
                            uint32_t target = (cur > step + LCD_FRAME_SIZE) ? (cur - step - LCD_FRAME_SIZE) : 0;
                            target = (target / LCD_FRAME_SIZE) * LCD_FRAME_SIZE;
                            f_lseek(&s_fil, target);
                            need_read_frame = 1;
                            while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                            Delay_ms(30);
                            break;
                        }
                        /* Nut Play/Pause: Nhan vao de Resume */
                        else if (tx >= 175 && tx < 265)
                        {
                            is_paused = 0;
                            need_read_frame = 1;
                            while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                            Delay_ms(20);
                            /* Reset moc thoi gian do FPS khi tiep tuc phat */
                            frame_count = 0;
                            last_fps_time = 0;
                            break;
                        }
                        /* Nut [ >> ] Tua toi 2s khi pause */
                        else if (tx >= 265 && tx < 355)
                        {
                            uint32_t step = 120UL * LCD_FRAME_SIZE;
                            uint32_t cur = s_fil.fptr;
                            uint32_t target = cur + step;
                            if (target + LCD_FRAME_SIZE >= s_fil.fsize)
                            {
                                target = (s_fil.fsize > LCD_FRAME_SIZE) ? (s_fil.fsize - LCD_FRAME_SIZE) : 0;
                            }
                            target = (target / LCD_FRAME_SIZE) * LCD_FRAME_SIZE;
                            f_lseek(&s_fil, target);
                            need_read_frame = 1;
                            while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                            Delay_ms(30);
                            break;
                        }
                        /* Nut EXIT */
                        else if (tx >= 355)
                        {
                            f_close(&s_fil);
                            while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                            Delay_ms(40);
                            return;
                        }
                    }
                    else if (ty >= 225)
                    {
                        /* Tua truc tiep tren seekbar khi dang pause */
                        int32_t seek_x = (int32_t)tx - 12;
                        if (seek_x < 0) seek_x = 0;
                        if (seek_x > 456) seek_x = 456;
                        uint32_t target = ((uint64_t)seek_x * (uint64_t)s_fil.fsize) / 456ULL;
                        target = (target / LCD_FRAME_SIZE) * LCD_FRAME_SIZE;
                        if (target + LCD_FRAME_SIZE >= s_fil.fsize)
                        {
                            target = (s_fil.fsize > LCD_FRAME_SIZE) ? (s_fil.fsize - LCD_FRAME_SIZE) : 0;
                        }
                        f_lseek(&s_fil, target);
                        need_read_frame = 1;
                        Delay_ms(40);
                        break;
                    }
                }
                Delay_ms(10);
            }
            continue;
        }

        /* 5. Doc cam ung FT5336 khi dang phat */
        if (Touch_IsPressed() && Touch_Read(&tx, &ty))
        {
            if (ty <= 45)
            {
                /* Nut [ << ] Tua lui 2s */
                if (tx >= 85 && tx < 175)
                {
                    uint32_t step = 120UL * LCD_FRAME_SIZE;
                    uint32_t cur = s_fil.fptr;
                    uint32_t target = (cur > step + LCD_FRAME_SIZE) ? (cur - step - LCD_FRAME_SIZE) : 0;
                    target = (target / LCD_FRAME_SIZE) * LCD_FRAME_SIZE;
                    f_lseek(&s_fil, target);
                    need_read_frame = 1;
                    while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                    Delay_ms(20);
                    /* Reset moc thoi gian do FPS de khong tinh thoi gian delay thao tac Seek */
                    frame_count = 0;
                    last_fps_time = 0;
                }
                /* Nut [ = ] Toggle sang Pause */
                else if (tx >= 175 && tx < 265)
                {
                    is_paused = 1;
                    need_read_frame = 0;
                    while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                    Delay_ms(30);
                }
                /* Nut [ >> ] Tua toi 2s */
                else if (tx >= 265 && tx < 355)
                {
                    uint32_t step = 120UL * LCD_FRAME_SIZE;
                    uint32_t cur = s_fil.fptr;
                    uint32_t target = cur + step;
                    if (target + LCD_FRAME_SIZE >= s_fil.fsize)
                    {
                        target = (s_fil.fsize > LCD_FRAME_SIZE) ? (s_fil.fsize - LCD_FRAME_SIZE) : 0;
                    }
                    target = (target / LCD_FRAME_SIZE) * LCD_FRAME_SIZE;
                    f_lseek(&s_fil, target);
                    need_read_frame = 1;
                    while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                    Delay_ms(20);
                    /* Reset moc thoi gian do FPS */
                    frame_count = 0;
                    last_fps_time = 0;
                }
                /* Nut [ EXIT ] */
                else if (tx >= 355)
                {
                    while (Touch_IsPressed() || Touch_Read(&tx, &ty)) Delay_ms(10);
                    Delay_ms(40);
                    break;
                }
            }
            else if (ty >= 225)
            {
                int32_t seek_x = (int32_t)tx - 12;
                if (seek_x < 0) seek_x = 0;
                if (seek_x > 456) seek_x = 456;
                uint32_t target = ((uint64_t)seek_x * (uint64_t)s_fil.fsize) / 456ULL;
                target = (target / LCD_FRAME_SIZE) * LCD_FRAME_SIZE;
                if (target + LCD_FRAME_SIZE >= s_fil.fsize)
                {
                    target = (s_fil.fsize > LCD_FRAME_SIZE) ? (s_fil.fsize - LCD_FRAME_SIZE) : 0;
                }
                f_lseek(&s_fil, target);
                need_read_frame = 1;
                Delay_ms(30);
                /* Reset moc thoi gian do FPS */
                frame_count = 0;
                last_fps_time = 0;
            }
        }

        /* Dong bo phan cung 60 FPS qua LTDC VSYNC (khong sleep them de dat tron 60 FPS) */
        (void)frame_start;
    }

    f_close(&s_fil);

    /* Cho nguoi dung nhac ngon tay hoan toan khoi man hinh de khong bi an nham vao Menu */
    while (Touch_IsPressed() || Touch_Read(&tx, &ty))
    {
        Delay_ms(10);
    }
    Delay_ms(60);
}

void MediaPlayer_RunGraphicsDemo(void)
{
    uint32_t fb = LCD_FRAMEBUFFER_0;
    uint16_t bar_w = LCD_WIDTH / 8;
    uint16_t colors[8] = {
        COLOR_WHITE, COLOR_YELLOW, COLOR_CYAN, COLOR_GREEN,
        COLOR_MAGENTA, COLOR_RED, COLOR_BLUE, COLOR_BLACK
    };

    /* 1. Chi hien thi duy nhat dai 8 mau cho, khong chu, khong khoi */
    for (uint8_t i = 0; i < 8; i++)
    {
        DMA2D_FillRect(fb, i * bar_w, 0, bar_w, LCD_HEIGHT, colors[i]);
    }
    LTDC_SetAddress(fb);

    /* Ghi nhan trang thai ban dau cua the nho */
    uint8_t was_present = SD_IsCardPresent();

    /* 2. Vong lap cho den khi the nho duoc cam vao hoac co cham man hinh */
    while (1)
    {
        uint16_t tx = 0, ty = 0;
        if ((GPIOI->IDR & (1U << 11)) || (Touch_IsPressed() && Touch_Read(&tx, &ty)))
        {
            Delay_ms(150);
            if (SD_IsCardPresent())
            {
                return;
            }
        }

        uint8_t is_now_present = SD_IsCardPresent();

        /* Phat hien su kien cam the: tu chua co the (0) -> vua cam the (1) */
        if (!was_present && is_now_present)
        {
            Delay_ms(80); /* Debounce tiep diem */
            if (SD_IsCardPresent())
            {
                return; /* Quay tro lai main de Mount ngay lap tuc */
            }
        }
        else if (!is_now_present)
        {
            was_present = 0;
        }

        Delay_ms(40);
    }
}


/* Bitmap font & integer formatting helpers */
static void uint_to_str(uint32_t val, char *buf)
{
    char tmp[12];
    int i = 0;
    if (val == 0) { buf[0] = '0'; buf[1] = '\0'; return; }
    while (val > 0)
    {
        tmp[i++] = (val % 10) + '0';
        val /= 10;
    }
    int j = 0;
    while (i > 0)
    {
        buf[j++] = tmp[--i];
    }
    buf[j] = '\0';
}

void LCD_DrawChar(uint32_t fb_addr, uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg)
{
    if (c < 32 || c > 126) c = '?';
    volatile uint16_t *fb = (volatile uint16_t *)fb_addr;
    const uint8_t *bitmap = Font8x8[c - 32];

    for (uint8_t row = 0; row < 8; row++)
    {
        uint16_t py = y + row;
        if (py >= LCD_HEIGHT) break;
        uint8_t line = bitmap[row];

        for (uint8_t col = 0; col < 8; col++)
        {
            uint16_t px = x + col;
            if (px >= LCD_WIDTH) break;

            if (line & (0x80 >> col))
            {
                fb[py * LCD_WIDTH + px] = fg;
            }
            else if (bg != 0x0001) /* 0x0001 = Trong suốt */
            {
                fb[py * LCD_WIDTH + px] = bg;
            }
        }
    }
}

void LCD_DrawString(uint32_t fb_addr, uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg)
{
    uint16_t cur_x = x;
    while (*str)
    {
        if (cur_x + 8 > LCD_WIDTH) break;
        LCD_DrawChar(fb_addr, cur_x, y, *str, fg, bg);
        cur_x += 8;
        str++;
    }
}

