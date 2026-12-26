/**
 * @file ltdc.c
 * @brief Bare-metal LTDC controller driver (480x272 RGB565 @ 60 Hz) and VBlank double-buffer reload for STM32F746G-DISCO.
 */

#include "ltdc.h"
#include "sdram.h"
#include "reg.h"

static void LTDC_GPIO_Config(void)
{
    /* 1. Bat clock cho cac Port GPIO tham gia hien thi: E, G, I, J, K */
    RCC->AHB1ENR |= (RCC_AHB1ENR_GPIOEEN | RCC_AHB1ENR_GPIOGEN |
                     RCC_AHB1ENR_GPIOIEN | RCC_AHB1ENR_GPIOJEN | RCC_AHB1ENR_GPIOKEN);
    (void)RCC->AHB1ENR;

    /* 2. Cau hinh Port E:
     * PE4 = LTDC_B0 -> Alternate Function AF14
     */
    GPIOE->MODER &= ~(3U << (4 * 2));
    GPIOE->MODER |=  (2U << (4 * 2));
    GPIOE->OSPEEDR |= (3U << (4 * 2));
    GPIOE->AFRL &= ~(0xFU << (4 * 4));
    GPIOE->AFRL |=  (14U << (4 * 4));

    /* 3. Cau hinh Port G:
     * PG12 = LTDC_B4 -> Alternate Function AF9
     */
    GPIOG->MODER &= ~(3U << (12 * 2));
    GPIOG->MODER |=  (2U << (12 * 2));
    GPIOG->OSPEEDR |= (3U << (12 * 2));
    GPIOG->AFRH &= ~(0xFU << ((12 - 8) * 4));
    GPIOG->AFRH |=  (9U << ((12 - 8) * 4));

    /* 4. Cau hinh Port I:
     * PI9  = LTDC_VSYNC (AF14)
     * PI10 = LTDC_HSYNC (AF14)
     * PI12 = LCD_DISP  -> Output Push-Pull, High Speed (khoi tao muc 0)
     * PI14 = LTDC_CLK   (AF14)
     * PI15 = LTDC_R0    (AF14)
     */
    GPIOI->MODER &= ~((3U << 18) | (3U << 20) | (3U << 24) | (3U << 28) | (3U << 30));
    GPIOI->MODER |=  ((2U << 18) | (2U << 20) | (1U << 24) | (2U << 28) | (2U << 30));
    GPIOI->OSPEEDR |= ((3U << 18) | (3U << 20) | (3U << 24) | (3U << 28) | (3U << 30));
    GPIOI->AFRH &= ~((0xFU << 4) | (0xFU << 8) | (0xFU << 16) | (0xFU << 24) | (0xFU << 28));
    GPIOI->AFRH |=  ((14U << 4) | (14U << 8) | (14U << 24) | (14U << 28));
    GPIOI->BSRR = (1U << (12 + 16));

    /* 5. Cau hinh Port J:
     * PJ0..PJ11, PJ13..PJ15 deu la AF14 (Red 1-7, Green 0-4, Blue 1-3)
     */
    GPIOJ->MODER = 0xAAAAAAAA;
    GPIOJ->OSPEEDR = 0xFFFFFFFF;
    GPIOJ->AFRL = 0xEEEEEEEE;
    GPIOJ->AFRH = 0xEEEEEEEE;

    /* 6. Cau hinh Port K:
     * PK0..PK2 = LTDC_G5..G7 (AF14)
     * PK3      = LCD_BL_CTRL -> Output Push-Pull, High Speed (khoi tao muc 0)
     * PK4..PK6 = LTDC_B5..B7 (AF14)
     * PK7      = LTDC_DE     (AF14)
     */
    GPIOK->MODER &= ~0x0000FFFF;
    GPIOK->MODER |= 0xAA6A;
    GPIOK->OSPEEDR |= 0x0000FFFF;
    GPIOK->AFRL &= ~0xFFFFFFFF;
    GPIOK->AFRL |=  0xEEEE0EEE;
    GPIOK->BSRR = (1U << (3 + 16));
}

void LTDC_Init(void)
{
    /* 1. Cau hinh GPIO chan ket noi LCD */
    LTDC_GPIO_Config();

    /* 2. Cap xung nhip cho khoi LTDC tren APB2 */
    RCC->APB2ENR |= RCC_APB2ENR_LTDCEN;
    (void)RCC->APB2ENR;
    __asm volatile ("dsb 0xF" ::: "memory");
    for (volatile int i = 0; i < 2000; i++);

    /* 3. Dinh thoi chuan nha san xuat cho panel Rocktech RK043FN48H (480x272):
     * HSYNC = 41, HBP = 13, ActiveW = 480, HFP = 32
     * VSYNC = 10, VBP = 2,  ActiveH = 272, VFP = 2
     *
     * SSCR: HSW = 41 - 1 = 40, VSH = 10 - 1 = 9
     * BPCR: AHBP = 41 + 13 - 1 = 53, AVBP = 10 + 2 - 1 = 11
     * AWCR: AAW = 53 + 480 = 533, AAH = 11 + 272 = 283
     * TWCR: TOTALW = 533 + 32 = 565, TOTALH = 283 + 2 = 285 (Tong 286 dong chuan OTA5180A)
     */
    LTDC->SSCR = (40U << 16) | 9U;
    LTDC->BPCR = (53U << 16) | 11U;
    LTDC->AWCR = (533U << 16) | 283U;
    LTDC->TWCR = (565U << 16) | 285U;

    /* 4. Mau nen (Background Color): Mau den */
    LTDC->BCCR = 0x00000000UL;

    /* 5. Cau hinh Layer 1 */
    /* 5.1 Vi tri cua so hien thi (Window Horizontal / Vertical Position) */
    /* Start = AHBP + 1 = 54, Stop = AAW = 533 */
    LTDC_Layer1->WHPCR = (533U << 16) | 54U;
    /* Start = AVBP + 1 = 12, Stop = AAH = 283 */
    LTDC_Layer1->WVPCR = (283U << 16) | 12U;

    /* 5.2 Dinh dang pixel: RGB565 (PFCR = 010b = 2U) */
    LTDC_Layer1->PFCR = 2U;

    /* 5.3 Nap dia chi Framebuffer khoi tao (SDRAM Bank 0) */
    LTDC_Layer1->CFBAR = LCD_FRAMEBUFFER_0;

    /* 5.4 Do dai dong va buoc nhay Pitch (CFBLR)
     * Bits 28:16: CFBP = Pitch (bytes) = 480 * 2 = 960
     * Bits 12:0:  CFBLL = Line Length (bytes) + 3 = 480 * 2 + 3 = 963
     */
    LTDC_Layer1->CFBLR = ((LCD_WIDTH * 2U) << 16) | (LCD_WIDTH * 2U + 3U);

    /* 5.5 So dong quet (Line Number): 272 dong */
    LTDC_Layer1->CFBLNR = LCD_HEIGHT;

    /* 5.6 Do mo Constant Alpha = 255 (hoan toan dac, hien thi 100%) */
    LTDC_Layer1->CACR = 255U;

    /* 5.7 Mau mac dinh ngoai khung: 0 */
    LTDC_Layer1->DCCR = 0U;

    /* 5.8 He so hoa tron Alpha (Blending Factors):
     * BF1 = 100b (Constant Alpha = 255)
     * BF2 = 101b (1 - Constant Alpha = 0)
     */
    LTDC_Layer1->BFCR = (4U << 8) | 5U;

    /* 5.9 Kich hoat Layer 1 */
    LTDC_Layer1->CR |= LTDC_LxCR_LEN;

    /* 6. Trinh tu bat nguon man hinh chuan Rocktech (Power-On Sequence):
     * Buoc 6.1: Keo LCD_DISP = 1 de cap nguon man hinh panel LCD
     */
    GPIOI->BSRR = (1U << 12);
    for (volatile int i = 0; i < 50000; i++);

    /* Buoc 6.2: Kich hoat bo dieu khien LTDC phat tin hieu quet truoc khi reload */
    LTDC->GCR |= LTDC_GCR_LTDCEN;

    /* Buoc 6.3: Nap bong cau hinh thanh ghi ngay lap tuc khi LTDC da bat */
    LTDC->SRCR = LTDC_SRCR_IMR;
    uint32_t imr_timeout = 100000;
    while ((LTDC->SRCR & LTDC_SRCR_IMR) && --imr_timeout);
    for (volatile int i = 0; i < 50000; i++);

    /* Buoc 6.4: Bat den nen Backlight LCD_BL_CTRL = 1 sau khi tin hieu quet da on dinh */
    GPIOK->BSRR = (1U << 3);
}

void LTDC_SetAddress(uint32_t framebuffer_address)
{
    LTDC_Layer1->CFBAR = framebuffer_address;
    LTDC->SRCR = LTDC_SRCR_IMR;
    uint32_t timeout = 100000;
    while ((LTDC->SRCR & LTDC_SRCR_IMR) && --timeout);
}

void LTDC_SwapBuffers_VBlank(uint32_t new_framebuffer_address)
{
    LTDC_Layer1->CFBAR = new_framebuffer_address;
    /* Vertical Blanking Reload: Yeu cau phan cung hoan doi tai VBLANK */
    LTDC->SRCR = LTDC_SRCR_VBR;

    /* Khoa cung 60 FPS theo tan so quet VSYNC cua man hinh (16.6ms):
     * Cho den khi tia quet den VBLANK thi moi tra quyen cho CPU de ghi frame ke tiep.
     * Triet tieu hoan toan hien tuong xe hinh (tearing) va rung giat do FPS chay nhanh hon 60Hz.
     */
    uint32_t timeout = 2000000;
    while ((LTDC->SRCR & LTDC_SRCR_VBR) && --timeout);
}

void LCD_Clear(uint32_t fb_address, uint16_t color_rgb565)
{
    volatile uint16_t *ptr = (volatile uint16_t *)fb_address;
    for (uint32_t i = 0; i < (LCD_WIDTH * LCD_HEIGHT); i++)
    {
        ptr[i] = color_rgb565;
    }
}
