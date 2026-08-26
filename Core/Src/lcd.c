#include "lcd.h"
#include "stm32f7xx_hal.h"
#include <stdint.h>
#include <stdbool.h>


// ===================== 硬件参数宏定义 =====================
#define LCD_WIDTH       272     // 屏幕X轴宽度（竖屏宽）
#define LCD_HEIGHT      480     // 屏幕Y轴高度（竖屏高）
#define FRAME_DELAY     5      // 帧延时(ms)，控制动画速度
#define PIXEL_BYTES     2       // RGB565像素字节数

// ===================== RGB565颜色宏定义 =====================
#define RED     0xF800  // 红色
#define GREEN   0x07E0  // 绿色
#define BLUE    0x001F  // 蓝色
#define WHITE   0xFFFF  // 白色
#define BLACK   0x0000  // 黑色
#define YELLOW  0xFFE0  // 黄色
#define CYAN    0x07FF  // 青色
#define MAGENTA 0xF81F  // 品红

// ===================== 动画参数配置（适配竖屏272x480） =====================
// 矩形参数（缩小尺寸，适配竖屏）
#define RECT_WIDTH      60      // 矩形X轴宽度
#define RECT_HEIGHT     80      // 矩形Y轴高度
#define RECT_SPEED_X    2       // X轴移动速度（左右）
#define RECT_SPEED_Y    3       // Y轴移动速度（上下）

// 圆形参数（竖屏中心坐标）
#define CIRCLE_CENTER_X 136     // 圆心X(竖屏中心：272/2)
#define CIRCLE_CENTER_Y 240     // 圆心Y(竖屏中心：480/2)
#define CIRCLE_MIN_R    10      // 最小半径
#define CIRCLE_MAX_R    50      // 最大半径（适配竖屏，防止超出）
#define CIRCLE_SCALE_SPEED 1    // 缩放速度



void LCD_Pixel_Set(uint16_t x, uint16_t y, uint16_t color)
{
	uint16_t *p_buf = (uint16_t *)LCD_BUFFER_ADDRESS_START;

	*(p_buf + (x*LCD_BUFFER_WIDTH) + y) = color;
}

// ===================== 基础绘图函数 =====================
/**
 * @brief  全屏清屏
 * @param  color: 清屏颜色(通常用黑色)
 */
void LCD_Clear(uint16_t color)
{
    uint16_t x, y;
    for(y = 0; y < LCD_HEIGHT; y++)
    {
        for(x = 0; x < LCD_WIDTH; x++)
        {
            LCD_Pixel_Set(x, y, color);
        }
    }
}

/**
 * @brief  绘制实心矩形
 * @param  x0: 左上角X坐标
 * @param  y0: 左上角Y坐标
 * @param  w:  宽度
 * @param  h:  高度
 * @param  color: 颜色
 */
void LCD_DrawFillRect(uint16_t x0, uint16_t y0, uint16_t w, uint16_t h, uint16_t color)
{
    uint16_t x, y;
    // 边界保护，防止超出竖屏屏幕
    if(x0 + w > LCD_WIDTH)  w = LCD_WIDTH - x0;
    if(y0 + h > LCD_HEIGHT) h = LCD_HEIGHT - y0;
    
    for(y = y0; y < y0 + h; y++)
    {
        for(x = x0; x < x0 + w; x++)
        {
            LCD_Pixel_Set(x, y, color);
        }
    }
}

/**
 * @brief  中点画圆算法(空心圆，高效无浮点运算)
 * @param  x0: 圆心X
 * @param  y0: 圆心Y
 * @param  r:  半径
 * @param  color: 颜色
 */
void LCD_DrawCircle(uint16_t x0, uint16_t y0, uint16_t r, uint16_t color)
{
    int16_t x = 0, y = r;
    int16_t delta = 1 - 2 * r;
    int16_t error = 0;

    while (y >= 0)
    {
        // 对称画8个点（圆的对称性）
        LCD_Pixel_Set(x0 + x, y0 + y, color);
        LCD_Pixel_Set(x0 + x, y0 - y, color);
        LCD_Pixel_Set(x0 - x, y0 + y, color);
        LCD_Pixel_Set(x0 - x, y0 - y, color);
        
        error = 2 * (delta + y) - 1;
        if (delta < 0 && error <= 0)
        {
            delta += 2 * ++x + 1;
            continue;
        }
        if (delta > 0 && error > 0)
        {
            delta -= 2 * --y + 1;
            continue;
        }
        delta += 2 * (++x - --y);
    }
}

// ===================== 屏保动画主函数 =====================
/**
 * @brief  启动屏保动画（死循环，无需返回）
 */
void LCD_Screensaver_Run(void)
{
    // 静态变量：保存动画状态（帧与帧之间不重置）
    static uint16_t rect_x = 0;                // 矩形X坐标
    static uint16_t rect_y = 0;                // 矩形Y坐标
    static int8_t rect_dir_x = RECT_SPEED_X;   // 矩形X方向速度
    static int8_t rect_dir_y = RECT_SPEED_Y;   // 矩形Y方向速度
    static uint16_t circle_r = CIRCLE_MIN_R;   // 圆当前半径
    static int8_t circle_scale_dir = 1;        // 圆缩放方向(1放大/-1缩小)
    static uint16_t shape_color = RED;         // 图形颜色
    
    // 初始化：开机清屏
    //LCD_Clear(BLACK);

    // 裸机死循环，永久运行动画
    //while(1)
    {
        // 1. 清屏（擦除上一帧画面）
        LCD_Clear(BLACK);

        // 2. 绘制当前帧图形
        // 绘制移动的实心矩形
        LCD_DrawFillRect(rect_x, rect_y, RECT_WIDTH, RECT_HEIGHT, shape_color);
        // 绘制缩放的空心圆
        LCD_DrawCircle(CIRCLE_CENTER_X, CIRCLE_CENTER_Y, circle_r, ~shape_color);

        // 3. 【已修正】竖屏边界反弹逻辑
        rect_x += rect_dir_x;
        rect_y += rect_dir_y;
        // X轴（左右）边界反弹：0 ~ 272-矩形宽度
        if(rect_x <= 0 || rect_x + RECT_WIDTH >= LCD_WIDTH)
        {
            rect_dir_x = -rect_dir_x;
        }
        // Y轴（上下）边界反弹：0 ~ 480-矩形高度
        if(rect_y <= 0 || rect_y + RECT_HEIGHT >= LCD_HEIGHT)
        {
            rect_dir_y = -rect_dir_y;
        }

        // 4. 更新圆形半径 + 缩放循环
        circle_r += circle_scale_dir;
        if(circle_r <= CIRCLE_MIN_R || circle_r >= CIRCLE_MAX_R)
        {
            circle_scale_dir = -circle_scale_dir;
        }

        // 5. 颜色动态切换
        if(rect_x % 20 == 0)
        {
            switch(shape_color)
            {
                case RED:   shape_color = GREEN; break;
                case GREEN: shape_color = BLUE;  break;
                case BLUE:  shape_color = YELLOW;break;
                case YELLOW:shape_color = CYAN;  break;
                case CYAN:  shape_color = MAGENTA;break;
                default:    shape_color = RED; break;
            }
        }

        // 6. 帧延时
        //HAL_Delay(FRAME_DELAY);
    }
}
