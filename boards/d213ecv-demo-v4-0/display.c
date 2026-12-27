/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"
#include <lvgl.h>

static lv_obj_t *marker, *readout, *pad, *level;
static unsigned taps;
static struct rt_device_pwm *pwm;
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, unsigned color, int radius)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_radius(obj, radius, 0);
    return obj;
}
static lv_obj_t *label(lv_obj_t *parent, int x, int y, const char *text, unsigned color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    return obj;
}
static void track(lv_event_t *event)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED)
    {
        taps++;
    }
    lv_obj_set_pos(marker, p.x - 32 - 17, p.y - 96 - 17);
    lv_label_set_text_fmt(readout, "X  %d      Y  %d      Presses  %u", p.x, p.y, taps);
    if (lv_event_get_code(event) != LV_EVENT_PRESSING)
    {
        rt_kprintf("GT911 %s %d %d count=%u\n", lv_event_get_code(event) == LV_EVENT_PRESSED ? "down" : "up", p.x, p.y, taps);
    }
}
static void set_light(unsigned percent)
{
    if (!pwm || rt_pwm_set(pwm, 3, 50000, 500 * percent) || rt_pwm_enable(pwm, 3))
    {
        lv_label_set_text(level, "PWM error");
        return;
    }
    lv_label_set_text_fmt(level, "Backlight   %u%%", percent);
    rt_kprintf("Backlight %u%%\n", percent);
}
static void brightness(lv_event_t *e)
{
    set_light((rt_ubase_t)lv_event_get_user_data(e));
}
static void swatch(lv_event_t *e)
{
    unsigned color = (rt_ubase_t)lv_event_get_user_data(e);
    lv_obj_set_style_bg_color(pad, lv_color_hex(color), 0);
    rt_kprintf("Panel color %06x\n", color);
}
void lv_user_gui_init(void)
{
    if (!lv_display_get_default())
    {
        rt_kprintf("LCD missing\n");
        return;
    }
    lv_obj_t *root = lv_screen_active();
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0d1829), 0);
    lv_obj_set_scrollable(root, false);
    label(root, 32, 26, "ArtInChip   /   D213ECV-DEMO-V4-0", 0xffffff);
    label(root, 770, 26, "LVGL 9.6.1     1024 x 600     RGB565", 0xbacadd);
    label(root, 32, 64, lv_indev_get_next(NULL) ? "GT911   /   Tap or drag inside the grid" : "GT911 unavailable", 0x56e6bf);
    readout = label(root, 704, 64, "X  --      Y  --      Presses  0", 0xffffff);
    pad = box(root, 32, 96, 960, 320, 0x172941, 0);
    for (int x = 80; x < 960; x += 80)
    {
        box(pad, x, 0, 1, 320, 0x344964, 0);
    }
    for (int y = 80; y < 320; y += 80)
    {
        box(pad, 0, y, 960, 1, 0x344964, 0);
    }
    marker = box(pad, 463, 143, 34, 34, 0x49ebbc, 17);
    box(marker, 10, 10, 14, 14, 0x0d1829, 7);
    lv_obj_set_clickable(pad, true);
    lv_obj_add_event_cb(pad, track, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(pad, track, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(pad, track, LV_EVENT_RELEASED, NULL);
    label(root, 32, 443, "Panel color", 0xc4d8ed);
    level = label(root, 704, 443, "Backlight", 0xc4d8ed);
    static const unsigned colors[] = { 0xff0000, 0x00ff00, 0x0000ff, 0xffffff, 0x000000, 0x172941 };
    for (int i = 0; i < 6; i++)
    {
        lv_obj_t *btn = box(root, 32 + i * 104, 478, 96, 78, colors[i], 10);
        lv_obj_set_clickable(btn, true);
        lv_obj_add_event_cb(btn, swatch, LV_EVENT_CLICKED, (void *)(rt_ubase_t)colors[i]);
        if (i == 5)
        {
            lv_obj_center(label(btn, 0, 0, "Reset", 0xffffff));
        }
    }
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *btn = box(root, 704 + i * 98, 478, 92, 78, 0x27415b, 10);
        lv_obj_set_clickable(btn, true);
        lv_obj_add_event_cb(btn, brightness, LV_EVENT_CLICKED, (void *)(rt_ubase_t)(25 * (i + 1)));
        lv_obj_t *txt = label(btn, 0, 0, "", 0xffffff);
        lv_label_set_text_fmt(txt, "%d%%", 25 * (i + 1));
        lv_obj_center(txt);
    }
    pwm = (void *)rt_device_find("pwm0");
    set_light(50);
    rt_kprintf("LVGL ready, touch=%d\n", lv_indev_get_next(NULL) != NULL);
}
