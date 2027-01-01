/* SPDX-License-Identifier: Apache-2.0 */
#include <rtdevice.h>
#include <rthw.h>
#include "aic_gpio_reg.h"
#include "board.h"
#include "gt911_fixture.h"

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

static struct rt_semaphore data_ready;
static volatile int irq_error;
static volatile int notifications;
static rt_uint32_t irq_bit;

static rt_err_t touch_ready(rt_device_t dev, rt_size_t size)
{
    /* The panel must mask level IRQs before delivering the notification. */
    if (!rt_interrupt_get_nest() || size != 1 ||
        (GT911_MODE >= 2 ? !!(aic_read32(AIC_GPIO_BASE + AIC_GPIO_IRQ_EN_OFFSET) & irq_bit)
                         : rt_device_control(dev, RT_TOUCH_CTRL_DISABLE_INT, RT_NULL)))
    {
        irq_error = 1;
    }
    ++notifications;
    return rt_sem_release(&data_ready);
}

static void busy(void *arg)
{
    irq_error = 1;
}

static int check_interrupts(rt_device_t touch)
{
    const rt_uint16_t flags = RT_DEVICE_OFLAG_RDONLY | RT_DEVICE_FLAG_INT_RX;
    const rt_bool_t level = GT911_MODE >= 2;
    rt_base_t irq = rt_pin_get(BSP_GT911_INT);
    rt_ubase_t enable = AIC_GPIO_BASE + AIC_GPIO_IRQ_EN_OFFSET;
    struct rt_touch_data point;

    CHECK(irq >= 0 && irq < 32);
    irq_bit = 1U << irq;
    CHECK(touch->flag & RT_DEVICE_FLAG_INT_RX);
    CHECK(touch->type == RT_Device_Class_Touch);
    CHECK(!(aic_read32(enable) & irq_bit));
    if (level)
    {
        /* A level arriving before the callback is set would stay masked. */
        CHECK(rt_device_open(touch, flags) == -RT_EINVAL);
        CHECK(!touch->ref_count && !(aic_read32(enable) & irq_bit));
    }
    CHECK(!rt_sem_init(&data_ready, "touch", 0, RT_IPC_FLAG_FIFO));
    CHECK(!rt_device_set_rx_indicate(touch, touch_ready));
    CHECK(!rt_pin_attach_irq(irq, PIN_IRQ_MODE_FALLING, busy, RT_NULL));
    CHECK(rt_device_open(touch, flags) == -RT_EBUSY);
    CHECK(!touch->ref_count && !(aic_read32(enable) & irq_bit));
    CHECK(!rt_pin_irq_enable(irq, PIN_IRQ_ENABLE));
    CHECK(!rt_device_open(touch, RT_DEVICE_OFLAG_RDONLY));
    CHECK(rt_device_control(touch, RT_TOUCH_CTRL_DISABLE_INT, RT_NULL) < 0);
    CHECK(!rt_device_close(touch));
    CHECK(aic_read32(enable) & irq_bit);
    CHECK(!rt_pin_detach_irq(irq));

    for (int pass = 0; pass < 3; pass++)
    {
        /* On the last open, test level delivery with a report already pending
         * at unmask. The model holds INT active until the status write. */
        CHECK(!rt_device_open(touch, flags));
        CHECK(check_trigger(irq));
        CHECK(aic_read32(enable) & irq_bit);
        if (level && pass == 2)
        {
            CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_DISABLE_INT, RT_NULL));
        }
        rt_kprintf("TOUCH IRQ %d ready\n", pass);
        if (level && pass == 2)
        {
            int active = GT911_MODE == 2 ? PIN_LOW : PIN_HIGH;

            for (int i = 0; i < 1000 && rt_pin_read(irq) != active; i++)
            {
                rt_thread_mdelay(1);
            }
            CHECK(rt_pin_read(irq) == active && notifications == 6);
            CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_ENABLE_INT, RT_NULL));
        }
        for (int i = 0; i < 3; i++)
        {
            const int events[] = {RT_TOUCH_EVENT_DOWN, RT_TOUCH_EVENT_MOVE, RT_TOUCH_EVENT_UP};
            int x = i ? 512 : 256;
            int y = i ? 300 : 150;

            /* No polling fallback. Only the ISR may wake this thread. */
            CHECK(!rt_sem_take(&data_ready, 3 * RT_TICK_PER_SECOND));
            CHECK(!irq_error && notifications == 3 * pass + i + 1);
            CHECK(!(aic_read32(enable) & irq_bit));
            CHECK(rt_device_read(touch, 0, &point, 0) == 0);
            CHECK(rt_device_read(touch, 0, &point, 1) == 1);
            CHECK(point.event == events[i] && point.track_id == 2);
            CHECK(point.x_coordinate == x && point.y_coordinate == y);
            CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_ENABLE_INT, RT_NULL));
        }
        CHECK(!rt_device_close(touch));
        CHECK(!(aic_read32(enable) & irq_bit));
        CHECK(rt_pin_irq_enable(irq, PIN_IRQ_ENABLE) < 0);
    }
    CHECK(!rt_device_set_rx_indicate(touch, RT_NULL));
    CHECK(!rt_sem_detach(&data_ready));
    return 0;
}

int main(void)
{
    rt_device_t touch = rt_device_find("touch");
    struct rt_touch_info info;
#ifdef RT_USING_DM
    struct rt_ofw_node *np = rt_ofw_get_alias_node("i2c", TOUCH_PORT);
    struct rt_ofw_node *panel;
    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find(BSP_GT911_BUS);
    struct rt_i2c_client *client;
    rt_device_t first = rt_device_find("i2c0");
    rt_uint8_t active;

    CHECK(np && np->dev && np->dev->drv && bus);
    CHECK(np->dev->user_data == bus && rt_ofw_data(np) == bus && bus->parent.ofw_node == np);
    CHECK(!rt_device_find("i2c1"));
    if (first)
    {
        struct rt_ofw_node *i2c0 = rt_ofw_get_alias_node("i2c", 0);
        CHECK(i2c0 && first->ofw_node == i2c0 && i2c0->dev && i2c0->dev->drv);
        rt_ofw_node_put(i2c0);
    }
    panel = rt_ofw_get_child_by_compatible(np, "goodix,gt911");
    rt_ofw_node_put(np);
    CHECK(panel);
    if (!touch)
    {
        rt_uint32_t reg;
        int disabled = !rt_ofw_node_is_available(panel);
        int missing = rt_ofw_prop_read_u32(panel, "reg", &reg) != RT_EOK;

        if (!disabled && !missing && reg == 0x5d)
        {
            CHECK(panel->dev && !panel->dev->drv && !rt_ofw_data(panel));
            CHECK(!!rt_device_find("gpio") == (rt_pin_get(BSP_GT911_INT) >= 0));
            rt_kprintf("TOUCH skipped gpio provider=%d PASS\n", !!rt_device_find("gpio"));
            rt_ofw_node_put(panel);
            return 0;
        }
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
    CHECK(rt_pin_get_named_pin(panel->dev, "reset", 0, RT_NULL, &active) == rt_pin_get(BSP_GT911_RESET));
    CHECK(active == PIN_LOW);
    CHECK(rt_pin_get_named_pin(panel->dev, "irq", 0, RT_NULL, &active) == rt_pin_get(BSP_GT911_INT));
    CHECK(active == PIN_HIGH);
    rt_ofw_node_put(panel);
#endif
    CHECK(touch && !rt_device_open(touch, RT_DEVICE_OFLAG_RDONLY));
    CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_GET_INFO, &info));
    CHECK(info.range_x == 1024 && info.range_y == 600);
#ifdef RT_USING_DM
    rt_kprintf("TOUCH ready %x %u %u i2c0=%d\n", client->client_addr,
               bus->config.max_hz, bus->config.usage_freq, !!first);
#else
    rt_kprintf("TOUCH ready static\n");
#endif

    /* Slot 0 sorts ahead of slot 2 in the next report. Keep the first finger. */
    CHECK(!read_event(touch, RT_TOUCH_EVENT_DOWN, 2, 256, 150));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_MOVE, 2, 512, 300));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_UP, 2, 512, 300));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_DOWN, 0, 768, 450));
    CHECK(!read_event(touch, RT_TOUCH_EVENT_UP, 0, 768, 450));
    CHECK(!rt_device_close(touch));
    if (GT911_MODE == GT911_CONFIG_ERROR)
    {
        CHECK(!(touch->flag & RT_DEVICE_FLAG_INT_RX));
        CHECK(rt_device_open(touch, RT_DEVICE_OFLAG_RDONLY | RT_DEVICE_FLAG_INT_RX) == -RT_EINVAL);
        CHECK(!touch->ref_count);
    }
    else
    {
        CHECK(!check_interrupts(touch));
    }
    rt_kprintf("TOUCH events PASS\n");
    return 0;
}
