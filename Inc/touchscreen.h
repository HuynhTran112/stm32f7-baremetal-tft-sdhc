/**
 * @file touchscreen.h
 * @brief Điều khiển cảm ứng điện dung FocalTech FT5336 qua I2C3 Bare-Metal
 */

#ifndef TOUCHSCREEN_H
#define TOUCHSCREEN_H

#include <stdint.h>

#define TS_MAX_X            480U
#define TS_MAX_Y            272U

/**
 * @brief Khởi tạo giao tiếp I2C3 và cấu hình chip cảm ứng FT5336
 * @return 1 nếu tìm thấy chip FT5336 thành công, 0 nếu thất bại
 */
uint8_t Touch_Init(void);

/**
 * @brief Kiểm tra có điểm chạm ngón tay hay không qua chân ngắt PI13 (Active-Low)
 * @return 1 nếu đang chạm, 0 nếu không chạm
 */
uint8_t Touch_IsPressed(void);

/**
 * @brief Đọc tọa độ điểm chạm đầu tiên (X, Y)
 * @param x Con trỏ nhận tọa độ X (0..479)
 * @param y Con trỏ nhận tọa độ Y (0..271)
 * @return 1 nếu đọc được tọa độ hợp lệ, 0 nếu không có điểm chạm
 */
uint8_t Touch_Read(uint16_t *x, uint16_t *y);

#endif /* TOUCHSCREEN_H */
