/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static volatile unsigned first, stale, edges;
static rt_base_t pin_a, pin_b;
static volatile int attach_result;
static void count_stale(void *arg)
{
    stale++;
    rt_pin_irq_enable(pin_b, PIN_IRQ_DISABLE);
}
static void replace_next(void *arg)
{
    first++;
    rt_pin_irq_enable(pin_a, PIN_IRQ_DISABLE);
    rt_pin_detach_irq(pin_b);
    attach_result = rt_pin_attach_irq(pin_b, PIN_IRQ_MODE_FALLING, count_stale, RT_NULL);
    if (!attach_result)
    {
        attach_result = rt_pin_irq_enable(pin_b, PIN_IRQ_ENABLE);
    }
}
int irqcheck(void)
{
    pin_a = rt_pin_get("PB.6");
    pin_b = rt_pin_get("PB.7");
    first = stale = 0;
    attach_result = -1;
    if (rt_pin_get("PA.18446744073709551616") >= 0)
    {
        return -RT_EINVAL;
    }
    rt_pin_mode(pin_a, PIN_MODE_INPUT_PULLUP);
    rt_pin_mode(pin_b, PIN_MODE_INPUT_PULLUP);
    if (!rt_pin_read(pin_a) || !rt_pin_read(pin_b))
    {
        rt_kprintf("PB.6 and PB.7 must both be high\n");
        return -1;
    }
    if (rt_pin_attach_irq(pin_a, PIN_IRQ_MODE_HIGH_LEVEL, replace_next, RT_NULL))
    {
        return -1;
    }
    if (rt_pin_attach_irq(pin_b, PIN_IRQ_MODE_HIGH_LEVEL, count_stale, RT_NULL))
    {
        rt_pin_detach_irq(pin_a);
        return -1;
    }
    rt_base_t state = rt_hw_interrupt_disable();
    rt_pin_irq_enable(pin_a, PIN_IRQ_ENABLE);
    rt_pin_irq_enable(pin_b, PIN_IRQ_ENABLE);
    rt_hw_interrupt_enable(state);
    rt_thread_mdelay(20);
    rt_pin_detach_irq(pin_a);
    rt_pin_detach_irq(pin_b);
    rt_kprintf("GPIO first=%u stale=%u reattach=%d\n", first, stale, attach_result);
    return first == 1 && !stale && !attach_result ? 0 : -1;
}
MSH_CMD_EXPORT(irqcheck, Check GPIO bank callback replacement);
static void count_edge(void *arg)
{
    edges++;
}
static int edgecheck(void)
{
    rt_base_t pin = rt_pin_get("PB.6");
    rt_pin_mode(pin, PIN_MODE_INPUT_PULLUP);
    edges = 0;
    if (rt_pin_attach_irq(pin, PIN_IRQ_MODE_RISING_FALLING, count_edge, RT_NULL))
    {
        return -1;
    }
    rt_pin_irq_enable(pin, PIN_IRQ_ENABLE);
    rt_kprintf("PB.6 both edges armed\n");
    rt_thread_mdelay(5000);
    rt_pin_detach_irq(pin);
    rt_kprintf("edges=%u\n", edges);
    return 0;
}
MSH_CMD_EXPORT(edgecheck, Count edges on PB.6);

static void check_result(void)
{
    int rc = irqcheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.gpio", RT_NULL, RT_NULL, 30);
