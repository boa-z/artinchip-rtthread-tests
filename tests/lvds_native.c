/* SPDX-License-Identifier: Apache-2.0 */
#include <rtdevice.h>
#include "board.h"
#include "aic_ge.h"
#include "aic_cmu_reg.h"

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("LCD FAIL %d %s\n", __LINE__, #expr); return -1; } } while (0)

static rt_device_t lcd;
static rt_uint16_t *back;

static int flip(void)
{
    CHECK(lcd && back);
    CHECK(rt_device_control(lcd, RTGRAPHIC_CTRL_PAN_DISPLAY, back + 1) == -RT_EINVAL);
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_PAN_DISPLAY, back));
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_WAIT_VSYNC, RT_NULL));
    rt_kprintf("BACK READY\n");
    return 0;
}
MSH_CMD_EXPORT(flip, Display second frame);

int main(void)
{
    struct rt_device_graphic_info info = {0};
    struct rt_device_rect_info rect = { .x = LCD_WIDTH - 1, .y = LCD_HEIGHT - 1, .width = 2, .height = 1 };
    rt_uint16_t *front;

    CHECK((aic_read32(AIC_CMU_BASE + AIC_CMU_DE_REG) & AIC_CMU_MODULE_DIV_MASK) == 4);
    CHECK((aic_read32(AIC_CMU_BASE + AIC_CMU_GE_REG) & AIC_CMU_MODULE_DIV_MASK) == 4);
    lcd = rt_device_find("lcd");
    CHECK(lcd && !rt_device_control(lcd, RTGRAPHIC_CTRL_GET_INFO, &info));
    CHECK(info.width == LCD_WIDTH && info.height == LCD_HEIGHT);
    CHECK(info.pixel_format == RTGRAPHIC_PIXEL_FORMAT_RGB565 && info.pitch == LCD_WIDTH * 2);
    CHECK(info.framebuffer && info.smem_len == 2 * LCD_HEIGHT * info.pitch);
    front = (rt_uint16_t *)info.framebuffer;
    back = front + LCD_WIDTH * LCD_HEIGHT;
    CHECK(rt_device_control(lcd, RTGRAPHIC_CTRL_RECT_UPDATE, &rect) == -RT_EINVAL);
    rect.width = 1;
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_RECT_UPDATE, &rect));
#ifdef BSP_LCD_ENABLE_PIN
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_POWEROFF, RT_NULL));
    CHECK(!(aic_read32(0x18700404UL) & (1U << 13)));
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_POWERON, RT_NULL));
    CHECK(aic_read32(0x18700404UL) & (1U << 13));
#endif
    CHECK(!aic_ge_rgb565(front, RT_NULL, LCD_WIDTH, LCD_WIDTH, LCD_HEIGHT, 0xffff0000));
    CHECK(!aic_ge_rgb565(back, RT_NULL, LCD_WIDTH, LCD_WIDTH, LCD_HEIGHT, 0xff0000ff));
    CHECK(!aic_ge_rgb565(back, RT_NULL, LCD_WIDTH, LCD_WIDTH / 2, LCD_HEIGHT, 0xff00ff00));
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_RECT_UPDATE, RT_NULL));
    CHECK(!rt_device_control(lcd, RTGRAPHIC_CTRL_WAIT_VSYNC, RT_NULL));
    rt_kprintf("FRONT READY\n");
    return 0;
}
