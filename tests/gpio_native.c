/* SPDX-License-Identifier: Apache-2.0 */
/* QEMU only. Exercise the same bank on CLIC and PLIC without external wiring. */
#include <rtdevice.h>
#include <rthw.h>
#include <aic_soc.h>
#include <aic_gpio_reg.h>

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("GPIO FAIL line %d\n", __LINE__); return -1; } } while (0)

static volatile unsigned int hits[2];
static rt_base_t peer;
static volatile int rearm_result = -1;

static void on_level(void *arg)
{
    rt_base_t pin = (rt_base_t)arg;

    rt_pin_irq_enable(pin, PIN_IRQ_DISABLE);
    hits[pin % 32 - 6]++;
}

static void replace_peer(void *arg)
{
    on_level(arg);
    rt_pin_detach_irq(peer);
    rearm_result = rt_pin_attach_irq(peer, PIN_IRQ_MODE_FALLING, on_level, (void *)peer);
    if (rearm_result == RT_EOK)
    {
        rearm_result = rt_pin_irq_enable(peer, PIN_IRQ_ENABLE);
    }
}

int main(void)
{
    rt_base_t a = rt_pin_get("PB.6");
    rt_base_t b = rt_pin_get("PB.7");
    rt_ubase_t bank = AIC_GPIO_BASE + AIC_GPIO_GROUP_STRIDE;
    rt_ubase_t cfg = bank + AIC_GPIO_PIN_CFG_OFFSET + 6 * 4;
    rt_base_t level;

#ifdef RT_USING_DM
    struct rt_ofw_node *np = rt_ofw_find_node_by_path("/gpio@18700000");
    struct rt_device_pin *gpio;
    rt_uint8_t mode, value;

    CHECK(np && np->dev && np->dev->drv && rt_device_find("gpio"));
    gpio = rt_ofw_data(np);
    CHECK(gpio && np->dev->user_data == gpio && gpio->parent.ofw_node == np);
    CHECK(gpio->pin_nr == AIC_GPIO_GROUP_COUNT * AIC_GPIO_PINS_PER_GROUP);
    CHECK(rt_pin_get_named_pin_count(np->dev, "test") == 2);
    CHECK(rt_pin_get_named_pin(np->dev, "test", 0, &mode, &value) == a);
    CHECK(mode == PIN_MODE_INPUT_PULLUP && value == PIN_HIGH);
    CHECK(rt_pin_get_named_pin(np->dev, "test", 1, &mode, &value) == b);
    CHECK(mode == PIN_MODE_INPUT_PULLDOWN && value == PIN_LOW);
    CHECK(rt_pin_get_named_pin(np->dev, "test", 2, RT_NULL, RT_NULL) < 0);
    rt_ofw_node_put(np);
#endif
    CHECK(a == 38 && b == 39);
    CHECK(rt_pin_get("PB.32") < 0 && rt_pin_get("PB.7x") < 0);
#ifdef AIC_SOC_D13X
    CHECK(rt_pin_get("PF.0") < 0);
#else
    CHECK(rt_pin_get("PF.0") == 160);
    CHECK(rt_pin_attach_irq(rt_pin_get("PG.0"), PIN_IRQ_MODE_RISING, on_level, RT_NULL) < 0);
#endif
    rt_pin_mode(a, PIN_MODE_OUTPUT);
    rt_pin_write(a, PIN_HIGH);
    CHECK(aic_read32(bank + 4) & (1U << 6));
    rt_pin_mode(a, PIN_MODE_OUTPUT_OD);
    rt_pin_write(a, PIN_LOW);
    CHECK(!(aic_read32(bank + 4) & (1U << 6)));
    CHECK((aic_read32(cfg) & AIC_GPIO_PIN_DIR_MASK) == (AIC_GPIO_PIN_DIR_OUTPUT << AIC_GPIO_PIN_DIR_SHIFT));
    rt_pin_write(a, PIN_HIGH);
    CHECK((aic_read32(cfg) & AIC_GPIO_PIN_DIR_MASK) == (AIC_GPIO_PIN_DIR_INPUT << AIC_GPIO_PIN_DIR_SHIFT));
    rt_pin_mode(a, PIN_MODE_INPUT_PULLDOWN);
    CHECK(rt_pin_read(a) == PIN_LOW);
    rt_pin_mode(a, PIN_MODE_INPUT_PULLUP);
    rt_pin_mode(b, PIN_MODE_INPUT_PULLUP);
    CHECK(rt_pin_read(a) == PIN_HIGH && rt_pin_read(b) == PIN_HIGH);
    CHECK(rt_pin_irq_enable(a, PIN_IRQ_ENABLE) < 0);
    CHECK(rt_pin_attach_irq(a, PIN_IRQ_MODE_HIGH_LEVEL, on_level, (void *)a) == RT_EOK);
    CHECK(rt_pin_attach_irq(b, PIN_IRQ_MODE_HIGH_LEVEL, on_level, (void *)b) == RT_EOK);
    level = rt_hw_interrupt_disable();
    rt_pin_irq_enable(a, PIN_IRQ_ENABLE);
    rt_pin_irq_enable(b, PIN_IRQ_ENABLE);
    rt_pin_irq_enable(a, PIN_IRQ_DISABLE);
    rt_hw_interrupt_enable(level);
    rt_thread_mdelay(20);
    CHECK(hits[0] == 0 && hits[1] == 1);
    CHECK(rt_pin_irq_enable(a, PIN_IRQ_ENABLE) == RT_EOK);
    rt_thread_mdelay(20);
    CHECK(hits[0] == 1 && hits[1] == 1);
    CHECK(rt_pin_detach_irq(a) == RT_EOK && rt_pin_detach_irq(b) == RT_EOK);
    CHECK(rt_pin_irq_enable(b, PIN_IRQ_ENABLE) < 0);

    /* Both lines start high. The new falling-edge handler must not inherit
     * the pending level event captured before the first callback ran. */
    peer = b;
    CHECK(rt_pin_attach_irq(a, PIN_IRQ_MODE_HIGH_LEVEL, replace_peer, (void *)a) == RT_EOK);
    CHECK(rt_pin_attach_irq(b, PIN_IRQ_MODE_HIGH_LEVEL, on_level, (void *)b) == RT_EOK);
    level = rt_hw_interrupt_disable();
    rt_pin_irq_enable(a, PIN_IRQ_ENABLE);
    rt_pin_irq_enable(b, PIN_IRQ_ENABLE);
    rt_hw_interrupt_enable(level);
    rt_thread_mdelay(20);
    CHECK(hits[0] == 2 && hits[1] == 1 && rearm_result == RT_EOK);
    CHECK(rt_pin_detach_irq(a) == RT_EOK && rt_pin_detach_irq(b) == RT_EOK);
    rt_kprintf("GPIO PASS\n");
    return 0;
}
