/* SPDX-License-Identifier: Apache-2.0 */
#include <rtdevice.h>
#include "board.h"

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("TOUCH FAIL %d %s\n", __LINE__, #expr); return -1; } } while (0)

#ifdef AIC_SOC_D13X
#define TOUCH_PORT 2
#else
#define TOUCH_PORT 3
#endif

static int read_event(rt_device_t touch, int event, int id, int x, int y)
{
    struct rt_touch_data point;

    for (int i = 0; i < 1000; i++)
    {
        CHECK(rt_device_read(touch, 0, &point, 0) == 0);
        if (rt_device_read(touch, 0, &point, 1) == 1)
        {
            CHECK(point.event == event && point.track_id == id);
            CHECK(point.x_coordinate == x && point.y_coordinate == y);
            return 0;
        }
        rt_thread_mdelay(5);
    }
    return -RT_ETIMEOUT;
}

int main(void)
{
    struct rt_ofw_node *np = rt_ofw_get_alias_node("i2c", TOUCH_PORT);
    struct rt_ofw_node *panel;
    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find(BSP_GT911_BUS);
    struct rt_i2c_client *client;
    rt_device_t touch = rt_device_find("touch");
    rt_device_t first = rt_device_find("i2c0");
    struct rt_touch_info info;

    CHECK(np && np->dev && np->dev->drv && bus);
    CHECK(np->dev->user_data == bus && rt_ofw_data(np) == bus && bus->parent.ofw_node == np);
    CHECK(!rt_device_find("i2c1"));
    if (first)
    {
        struct rt_ofw_node *i2c0 = rt_ofw_get_alias_node("i2c", 0);
        CHECK(i2c0 && first->ofw_node == i2c0 && i2c0->dev && i2c0->dev->drv);
    }
    panel = rt_ofw_get_child_by_compatible(np, "goodix,gt911");
    CHECK(panel);
    if (!touch)
    {
        rt_uint32_t reg;
        int disabled = !rt_ofw_node_is_available(panel);
        int missing = rt_ofw_prop_read_u32(panel, "reg", &reg) != RT_EOK;

        CHECK(!panel->dev && !rt_ofw_data(panel));
        CHECK(disabled || missing || reg > RT_UINT16_MAX);
        rt_ofw_node_put(panel);
        rt_kprintf("TOUCH skipped %s PASS\n", disabled ? "disabled" : missing ? "missing" : "oversized");
        return 0;
    }
    CHECK(panel->dev && panel->dev->drv && panel->dev->ofw_node == panel);
    CHECK(touch->ofw_node == panel && rt_ofw_data(panel) == touch);
    client = rt_container_of(panel->dev, struct rt_i2c_client, parent);
    CHECK(client->bus == bus);
    rt_ofw_node_put(panel);
    CHECK(!rt_device_open(touch, RT_DEVICE_OFLAG_RDONLY));
    CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_GET_INFO, &info));
    CHECK(info.range_x == 1024 && info.range_y == 600);
    rt_kprintf("TOUCH ready %x %u %u i2c0=%d\n", client->client_addr,
               bus->config.max_hz, bus->config.usage_freq, !!first);

    /* Slot 0 sorts ahead of slot 2 in the next report. Keep the first finger. */
    CHECK(!read_event(touch, RT_TOUCH_EVENT_DOWN, 2, 256, 150));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_MOVE, 2, 512, 300));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_UP, 2, 512, 300));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_DOWN, 0, 768, 450));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_UP, 0, 768, 450));
    CHECK(!rt_device_close(touch));
    rt_kprintf("TOUCH events PASS\n");
    return 0;
}
