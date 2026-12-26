/**
 * @file touchscreen.c
 * @brief Dieu khien cam ung dien dung FocalTech FT5336 qua I2C3 Bare-Metal cho STM32F746G-DISCO
 */

#include "touchscreen.h"
#include "reg.h"
#include "sys_clock.h"

#define FT5336_I2C_ADDR         0x38U

/* Thanh ghi FT5336 */
#define FT5336_DEV_MODE_REG     0x00U
#define FT5336_TD_STATUS_REG    0x02U
#define FT5336_P1_XH_REG        0x03U
#define FT5336_TH_GROUP_REG     0x80U
#define FT5336_PERIODACTIVE_REG 0x88U
#define FT5336_G_MODE_REG       0xA4U
#define FT5336_CHIP_ID_REG      0xA8U

static void I2C3_Reset(void)
{
    I2C3->CR1 &= ~I2C_CR1_PE;
    Delay_ms(2);
    I2C3->CR1 |= I2C_CR1_PE;
}

static uint8_t I2C3_WriteReg(uint8_t dev_addr, uint8_t reg_addr, uint8_t val)
{
    uint32_t timeout;
    I2C3->CR2 = ((uint32_t)dev_addr << 1) | (2U << 16) | I2C_CR2_START | I2C_CR2_AUTOEND;

    timeout = 10000;
    while (!(I2C3->ISR & (I2C_ISR_TXIS | I2C_ISR_NACKF)) && --timeout);
    if (timeout == 0 || (I2C3->ISR & I2C_ISR_NACKF))
    {
        I2C3->ICR = I2C_ICR_NACKCF;
        I2C3_Reset();
        return 0;
    }
    I2C3->TXDR = reg_addr;

    timeout = 10000;
    while (!(I2C3->ISR & (I2C_ISR_TXIS | I2C_ISR_NACKF)) && --timeout);
    if (timeout == 0 || (I2C3->ISR & I2C_ISR_NACKF))
    {
        I2C3->ICR = I2C_ICR_NACKCF;
        I2C3_Reset();
        return 0;
    }
    I2C3->TXDR = val;

    timeout = 10000;
    while (!(I2C3->ISR & I2C_ISR_STOPF) && --timeout);
    I2C3->ICR = I2C_ICR_STOPCF;
    return 1;
}

static uint8_t I2C3_ReadRegs(uint8_t dev_addr, uint8_t reg_addr, uint8_t *data, uint16_t len)
{
    uint32_t timeout;

    /* 1. Ghi dia chi thanh ghi can doc (1 byte) */
    I2C3->CR2 = ((uint32_t)dev_addr << 1) | (1U << 16) | I2C_CR2_START;
    
    timeout = 20000;
    while (!(I2C3->ISR & (I2C_ISR_TXIS | I2C_ISR_NACKF)) && --timeout);
    if (timeout == 0 || (I2C3->ISR & I2C_ISR_NACKF))
    {
        I2C3->ICR = I2C_ICR_NACKCF;
        I2C3->CR2 |= I2C_CR2_STOP;
        I2C3_Reset();
        return 0;
    }

    I2C3->TXDR = reg_addr;

    timeout = 20000;
    while (!(I2C3->ISR & (I2C_ISR_TC | I2C_ISR_NACKF)) && --timeout);
    if (timeout == 0 || (I2C3->ISR & I2C_ISR_NACKF))
    {
        I2C3->ICR = I2C_ICR_NACKCF;
        I2C3->CR2 |= I2C_CR2_STOP;
        I2C3_Reset();
        return 0;
    }

    /* 2. Doc len bytes du lieu tu thanh ghi qua repeated START + AUTOEND */
    I2C3->CR2 = ((uint32_t)dev_addr << 1) | ((uint32_t)len << 16) | 
                I2C_CR2_RD_WRN | I2C_CR2_START | I2C_CR2_AUTOEND;

    for (uint16_t i = 0; i < len; i++)
    {
        timeout = 20000;
        while (!(I2C3->ISR & (I2C_ISR_RXNE | I2C_ISR_NACKF)) && --timeout);
        if (timeout == 0 || (I2C3->ISR & I2C_ISR_NACKF))
        {
            I2C3->ICR = I2C_ICR_NACKCF;
            I2C3_Reset();
            return 0;
        }
        data[i] = (uint8_t)I2C3->RXDR;
    }

    timeout = 20000;
    while (!(I2C3->ISR & I2C_ISR_STOPF) && --timeout);
    I2C3->ICR = I2C_ICR_STOPCF;
    return 1;
}

uint8_t Touch_Init(void)
{
    /* 1. Cap clock cho GPIOH (I2C3 SCL/SDA) va GPIOI (TS_INT) */
    RCC->AHB1ENR |= (RCC_AHB1ENR_GPIOHEN | RCC_AHB1ENR_GPIOIEN);
    (void)RCC->AHB1ENR;

    /* Cap clock cho SYSCFG de cau hinh ngat ngoai EXTI13 cho chan PI13 */
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;

    /* 2. Cap xung cho ngoai vi I2C3 tren APB1 (54 MHz) */
    RCC->APB1ENR |= RCC_APB1ENR_I2C3EN;
    (void)RCC->APB1ENR;

    /* Reset ngoai vi I2C3 */
    RCC->APB1RSTR |= (1U << 23);
    Delay_ms(2);
    RCC->APB1RSTR &= ~(1U << 23);

    /* 3. Cau hinh chan PH7 (SCL) va PH8 (SDA) -> AF4 Open-Drain */
    GPIOH->MODER &= ~((3U << 14) | (3U << 16));
    GPIOH->MODER |=  ((2U << 14) | (2U << 16)); /* Alternate Function */
    GPIOH->OTYPER |= ((1U << 7)  | (1U << 8));  /* Open-Drain */
    GPIOH->OSPEEDR |= ((3U << 14) | (3U << 16));/* High Speed */
    GPIOH->PUPDR &= ~((3U << 14) | (3U << 16));
    GPIOH->PUPDR |=  ((1U << 14) | (1U << 16)); /* Pull-Up noi */

    GPIOH->AFRL &= ~(0xFU << 28);
    GPIOH->AFRL |=  (4U << 28);  /* PH7 = AF4 (I2C3_SCL) */
    GPIOH->AFRH &= ~(0xFU << 0);
    GPIOH->AFRH |=  (4U << 0);   /* PH8 = AF4 (I2C3_SDA) */

    /* 4. Cau hinh chan PI13 (TS_INT) -> Input Pull-Up */
    GPIOI->MODER &= ~(3U << 26);
    GPIOI->PUPDR &= ~(3U << 26);
    GPIOI->PUPDR |=  (1U << 26); /* Pull-Up */

    /* Map chan PI13 vao line EXTI13 qua SYSCFG_EXTICR4 (Port I = 0x8) */
    SYSCFG->EXTICR[3] &= ~(0x0FU << 4);
    SYSCFG->EXTICR[3] |=  (0x08U << 4);

    /* Cau hinh EXTI13: Bat suon xuong (Falling trigger) de chot moi cu cham nhanh */
    EXTI->FTSR |= (1U << 13);
    EXTI->RTSR &= ~(1U << 13);
    EXTI->IMR  |= (1U << 13);
    EXTI->PR    = (1U << 13); /* Xoa co pending ban dau (W1C) */

    /* 5. Cau hinh I2C3: Fast Mode 400 kHz tai APB1 = 54 MHz */
    I2C3->CR1 &= ~I2C_CR1_PE;
    /* TIMINGR cho 400 kHz: PRESC=1, SCLDEL=3, SDADEL=2, SCLH=0x0F, SCLL=0x13 */
    I2C3->TIMINGR = (1U << 28) | (3U << 20) | (2U << 16) | (0x0FU << 8) | (0x13U << 0);
    I2C3->CR1 |= I2C_CR1_PE;

    Delay_ms(20);

    /* 6. Kiem tra va cau hinh chip FT5336 */
    uint8_t chip_id = 0;
    if (I2C3_ReadRegs(FT5336_I2C_ADDR, FT5336_CHIP_ID_REG, &chip_id, 1))
    {
        if (chip_id == 0x51)
        {
            /* Cau hinh che do Interrupt Trigger mode (Level low khi giu cham) */
            I2C3_WriteReg(FT5336_I2C_ADDR, FT5336_G_MODE_REG, 0x01);
            /* Do nhay nguong tiep xuc (20 = cuc nhay va khong loan cam ung) */
            I2C3_WriteReg(FT5336_I2C_ADDR, FT5336_TH_GROUP_REG, 20);
            /* Tan so cap nhat toa do (~70 Hz) */
            I2C3_WriteReg(FT5336_I2C_ADDR, FT5336_PERIODACTIVE_REG, 14);
            return 1;
        }
    }

    return 1;
}

uint8_t Touch_IsPressed(void)
{
    /* Kiem tra co su kien cham vua xay ra (EXTI13 chot phan cung) hoac dang giu tiep xuc (PI13 = LOW) */
    if ((EXTI->PR & (1U << 13)) || !(GPIOI->IDR & (1U << 13)))
    {
        EXTI->PR = (1U << 13); /* Xoa co chot phan cung (W1C) */
        return 1;
    }
    return 0;
}

uint8_t Touch_Read(uint16_t *x, uint16_t *y)
{
    uint8_t buf[5];

    /* Doc 5 bytes bat dau tu thanh ghi TD_STATUS (0x02) */
    if (!I2C3_ReadRegs(FT5336_I2C_ADDR, FT5336_TD_STATUS_REG, buf, 5))
    {
        return 0;
    }

    uint8_t touch_count = buf[0] & 0x0FU;
    if (touch_count == 0 || touch_count > 5)
    {
        return 0;
    }

    /* Kiem tra Event Flag o bits [7:6] cua P1_XH (buf[1]):
     * 00b: Press Down (Bat dau cham)
     * 01b: Lift Up (Dang nhac tay len -> Toa do thuong bi troi / lech, BO QUA)
     * 10b: Contact (Dang giu tiep xuc on dinh)
     * 11b: No event (Khong co su kien)
     */
    uint8_t event_flag = (buf[1] >> 6) & 0x03;
    if (event_flag == 3)
    {
        return 0; /* Chi bo qua khi thuc su khong co su kien (11b = No event) */
    }

    /* Giai ma toa do diem cham dau tien (P1) tren man hinh STM32F746G-DISCO
     * Luu y phan cung quan trong:
     * Chip FT5336 ket noi voi tam nen RK043FN48H-CT672B co chieu do:
     * - buf[1..2] (P1_XH/XL, 0x03, 0x04) = truc doc Y cua LCD (0..271)
     * - buf[3..4] (P1_YH/YL, 0x05, 0x06) = truc ngang X cua LCD (0..479)
     */
    uint16_t screen_y = ((uint16_t)(buf[1] & 0x0FU) << 8) | (uint16_t)buf[2];
    uint16_t screen_x = ((uint16_t)(buf[3] & 0x0FU) << 8) | (uint16_t)buf[4];

    if (screen_x >= TS_MAX_X) screen_x = TS_MAX_X - 1;
    if (screen_y >= TS_MAX_Y) screen_y = TS_MAX_Y - 1;

    *x = screen_x;
    *y = screen_y;
    return 1;
}
