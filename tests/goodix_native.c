/* SPDX-License-Identifier: Apache-2.0 */
/* QEMU only. Exercise the generic input driver and its touch device together. */
#include <rtdevice.h>
#include <rthw.h>
#include "board.h"
#include "aic_gpio_reg.h"
#include "gt911_fixture.h"

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("TOUCH FAIL %d %s\n", __LINE__, #expr); return -1; } } while (0)

static struct rt_semaphore ready;
static struct rt_touch_data reports[5];
static unsigned int callbacks;
static int error;
static rt_uint32_t irq_bit;
static unsigned int frames;
static unsigned int slot;
static unsigned int active;

/* The input interface carries all slots. The touch callback reads the last
 * slot in each synchronized report. Verify both views of the same contacts. */
static rt_bool_t on_input(struct rt_input_handler *handler, struct rt_input_event *ev)
{
    const unsigned int masks[] = {4, 5, 1, 1, 0};

    if (ev->type == EV_ABS && ev->code == ABS_MT_SLOT)
    {
        slot = ev->value;
    }
    else if (ev->type == EV_ABS && ev->code == ABS_MT_TRACKING_ID)
    {
        if (slot >= 5 || (ev->value != -1 && ev->value != slot))
        {
            error = 1;
        }
        else if (ev->value == -1)
        {
            active &= ~(1U << slot);
        }
        else
        {
            active |= 1U << slot;
        }
    }
    else if (ev->type == EV_SYN && ev->code == SYN_REPORT)
    {
        if (frames >= RT_ARRAY_SIZE(masks) || active != masks[frames])
        {
            error = 1;
        }
        ++frames;
    }
    return RT_FALSE;
}

static int irq_enabled(void)
{
    return !!(aic_read32(AIC_GPIO_BASE + AIC_GPIO_IRQ_EN_OFFSET) & irq_bit);
}

static rt_err_t on_touch(rt_device_t dev, rt_size_t size)
{
    if (rt_interrupt_get_nest() || size != 1 || callbacks >= RT_ARRAY_SIZE(reports) ||
        (GT911_MODE >= 2 && irq_enabled()) ||
        rt_device_read(dev, 0, &reports[callbacks], 1) != 1)
    {
        error = 1;
    }
    ++callbacks;
    return rt_sem_release(&ready);
}

int main(void)
{
    rt_device_t touch = rt_device_find("touch0");
    rt_device_t input = rt_device_find("input0");
    rt_base_t irq = rt_pin_get(BSP_GT911_INT);
    struct rt_touch_info info;
    struct rt_ofw_node *panel;
    struct rt_input_handler handler = {.callback = on_input};
    const int polling = GT911_MODE == GT911_CONFIG_ERROR;
    const int rotated = GT911_MODE == 3;

    CHECK(input && touch && !rt_device_find("touch"));
    panel = input->ofw_node;
    CHECK(panel && panel->dev && panel->dev->drv);
    CHECK(rt_pin_get_named_pin(panel->dev, "irq", 0, RT_NULL, RT_NULL) == irq);
#ifdef RT_TOUCH_PIN_IRQ
    CHECK(((rt_touch_t)touch)->config.irq_pin.pin == PIN_IRQ_PIN_NONE);
#endif
    CHECK(irq >= 0 && irq < 32);
    irq_bit = 1U << irq;
    CHECK(irq_enabled() == !polling);
    CHECK(polling || check_trigger(irq));
    handler.idev = rt_container_of(input, struct rt_input_device, parent);
    CHECK(!rt_input_add_handler(&handler));
    CHECK(!rt_sem_init(&ready, "events", 0, RT_IPC_FLAG_FIFO));
    CHECK(!rt_device_set_rx_indicate(touch, on_touch));
    CHECK(!rt_device_open(touch, RT_DEVICE_OFLAG_RDONLY | RT_DEVICE_FLAG_INT_RX));
    CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_GET_INFO, &info));
    CHECK(info.range_x == (rotated ? 600 : 1024) && info.range_y == (rotated ? 1024 : 600));
    CHECK(info.vendor == RT_TOUCH_VENDOR_GT && (polling || info.point_num == 5));
    rt_kprintf("TOUCH ready input %d\n", GT911_MODE);

    for (int i = 0; i < RT_ARRAY_SIZE(reports); ++i)
    {
        /* Slot 0 appears before 2, stays down across its release and moves. */
        const int events[] = {RT_TOUCH_EVENT_DOWN, RT_TOUCH_EVENT_MOVE, RT_TOUCH_EVENT_UP,
                              RT_TOUCH_EVENT_MOVE, RT_TOUCH_EVENT_UP};
        const int x[] = {256, 512, 512, 1023, 1023};
        const int y[] = {150, 300, 300, 599, 599};
        const struct rt_touch_data *point = &reports[i];

        CHECK(!rt_sem_take(&ready, 3 * RT_TICK_PER_SECOND));
        CHECK(!error && point->event == events[i] && point->track_id == (i < 3 ? 2 : 0));
        CHECK(point->x_coordinate == (rotated ? y[i] : x[i]));
        CHECK(point->y_coordinate == (rotated ? 1023 - x[i] : y[i]));
    }
    /* Let the worker acknowledge the final report and rearm a level IRQ. */
    rt_thread_mdelay(30);
    CHECK(!error && callbacks == RT_ARRAY_SIZE(reports) && irq_enabled() == !polling);
    CHECK(frames == callbacks);
    CHECK(!rt_input_del_handler(&handler));
    CHECK(!rt_device_close(touch));
    CHECK(irq_enabled() == !polling);
    CHECK(!rt_device_set_rx_indicate(touch, RT_NULL));
    CHECK(!rt_sem_detach(&ready));
    CHECK(!rt_bus_remove_device(panel->dev));
    CHECK(!rt_device_find("input0") && !rt_device_find("touch0"));
    CHECK(!irq_enabled() && rt_pin_irq_enable(irq, PIN_IRQ_ENABLE) < 0);
    CHECK(rt_i2c_bus_device_find(BSP_GT911_BUS));
    rt_kprintf("TOUCH events PASS\n");
    return 0;
}
