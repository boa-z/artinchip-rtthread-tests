/* SPDX-License-Identifier: Apache-2.0 */
/* QEMU only: sets the RTC and intentionally expires the watchdog. */
#include <rtdevice.h>
#include <drivers/dev_alarm.h>
#include <aic_soc.h>
#include <aic_gpio_reg.h>

#ifdef RT_USING_DM
#include <drivers/core/power.h>
#include <drivers/pic.h>
#endif

#ifdef BSP_UART_DMA
#include <interrupt.h>
#include "aic_uart_reg.h"
#include "aic_dma_copy.h"
#define CH3_CONFIG 0x100001cc
#define CH3_PACKAGES 0x100001f0
#ifdef AIC_SOC_D13X
#define RAM_PORT 0U
#else
#define RAM_PORT 1U
#endif
#endif

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("FAIL line %d\n", __LINE__); return -1; } } while (0)

static volatile unsigned int alarms;

static void fired(rt_alarm_t alarm, time_t when)
{
    alarms++;
}

static int serial_check(const char *name, char token, int saturated)
{
    rt_device_t port = rt_device_find(name);
    char reply = 0;

#ifdef RT_USING_SERIAL_V2
    rt_uint8_t tx[193], rx[49];
    rt_size_t received = 0;
    rt_uint16_t flags = RT_SERIAL_RX_NON_BLOCKING | RT_SERIAL_TX_BLOCKING;
    CHECK(port && !rt_device_open(port, RT_DEVICE_OFLAG_RDWR | flags));
    tx[0] = token;
    for (int i = 1; i < sizeof(tx); i++)
    {
        tx[i] = i - 1;
    }
#ifdef BSP_UART_DMA
    rt_uint32_t packages = aic_read32(CH3_PACKAGES);
    rt_uint32_t request = 16U + name[4] - '0';
#endif
    CHECK(rt_device_write(port, 0, tx, sizeof(tx)) == sizeof(tx));
#ifdef BSP_UART_DMA
    if (!saturated)
    {
        CHECK(aic_read32(CH3_CONFIG) == (RAM_PORT | (request << 16) | (1U << 24)));
        CHECK(aic_read32(CH3_PACKAGES) - packages >= 3);
        packages = aic_read32(CH3_PACKAGES);
    }
#endif
    /* Let the host reply only after sampling the TX descriptor. */
#ifdef BSP_UART_DMA
    /* Accumulate a burst before the first RX interrupt, independently of
     * socket fragmentation and host scheduling. TX has already drained. */
    int id = name[4] - '0';
    aic_write32(AIC_UART_BASE(id) + UART_IER, 0);
    aic_write32(AIC_UART_BASE(id) + UART_THR, token);
    rt_tick_t start = rt_tick_get();
    while (aic_read32(AIC_UART_BASE(id) + UART_RFL) < sizeof(rx))
    {
        CHECK(rt_tick_get() - start < 5 * RT_TICK_PER_SECOND);
    }
    aic_write32(AIC_UART_BASE(id) + UART_IER, UART_IER_RDA);
#else
    CHECK(rt_device_write(port, 0, &token, 1) == 1);
#endif
    for (int i = 0; i < 100 && received < sizeof(rx); i++)
    {
        rt_ssize_t len = rt_device_read(port, 0, rx + received, sizeof(rx) - received);
        CHECK(len >= 0);
        received += len;
        rt_thread_mdelay(10);
    }
#ifdef BSP_UART_DMA
    if (!saturated)
    {
        if (received != sizeof(rx) || aic_read32(CH3_CONFIG) != ((RAM_PORT << 16) | request | (1U << 8)))
        {
            rt_kprintf("%c cfg %x len %u pkg %u -> %u rfl %u ier %x\n", token, aic_read32(CH3_CONFIG),
                       (unsigned)received, packages, aic_read32(CH3_PACKAGES),
                       aic_read32(AIC_UART_BASE(id) + UART_RFL), aic_read32(AIC_UART_BASE(id) + UART_IER));
        }
        CHECK(aic_read32(CH3_CONFIG) == ((RAM_PORT << 16) | request | (1U << 8)));
        CHECK(aic_read32(CH3_PACKAGES) != packages);
    }
    else
    {
        CHECK(aic_read32(CH3_PACKAGES) == packages);
    }
#endif
    if (received != sizeof(rx) || rx[0] != token + 1)
    {
        rt_kprintf("short %u first %x\n", (unsigned)received, rx[0]);
    }
    CHECK(received == sizeof(rx) && rx[0] == token + 1);
    for (int i = 1; i < sizeof(rx); i++)
    {
        CHECK(rx[i] == i - 1);
    }
    CHECK(!rt_device_close(port));
    CHECK(!rt_device_open(port, RT_DEVICE_OFLAG_RDWR | RT_SERIAL_RX_BLOCKING | RT_SERIAL_TX_NON_BLOCKING));
#else
    CHECK(port && rt_device_open(port, RT_DEVICE_OFLAG_RDWR | RT_DEVICE_FLAG_INT_RX) == RT_EOK);
#endif
    CHECK(rt_device_write(port, 0, &token, 1) == 1);
    for (int i = 0; i < 100; i++)
    {
        if (rt_device_read(port, 0, &reply, 1) == 1)
        {
            break;
        }
        rt_thread_mdelay(10);
    }
    CHECK(reply == token + 1);
    CHECK(rt_device_close(port) == RT_EOK);
    return 0;
}

#ifdef BSP_UART_DMA
static int dma_loopback(int cancel)
{
    rt_device_t port = rt_device_find("uart1");
    rt_uint8_t tx[32], rx[32];
    rt_uint32_t sent = aic_read32(CH3_PACKAGES);
    rt_uint32_t received = aic_read32(CH3_PACKAGES + 0x40);
    rt_uint16_t flags = RT_SERIAL_RX_NON_BLOCKING | RT_SERIAL_TX_NON_BLOCKING;

    CHECK(port && !rt_device_open(port, RT_DEVICE_OFLAG_RDWR | flags));
    for (int i = 0; i < sizeof(tx); i++)
    {
        tx[i] = i + 32;
    }
    /* UART MCR loopback keeps both completions pending on channels 3 and 4. */
    aic_write32(AIC_UART_BASE(1) + UART_MCR, 1U << 4);
    rt_hw_interrupt_mask(AIC_IRQ_VECTOR(32));
    CHECK(rt_device_write(port, 0, tx, sizeof(tx)) == sizeof(tx));
    rt_thread_mdelay(10);
    CHECK(aic_read32(CH3_PACKAGES) == sent + 1);
    CHECK(aic_read32(CH3_PACKAGES + 0x40) == received + 1);
    CHECK(aic_read32(CH3_CONFIG + 0x40) == ((RAM_PORT << 16) | 17U | (1U << 8)));
    if (cancel)
    {
        CHECK(!rt_device_close(port));
        CHECK(!(aic_read32(0x10000000) & 0xff000U));
        rt_hw_interrupt_umask(AIC_IRQ_VECTOR(32));
        rt_thread_mdelay(150);
    }
    else
    {
        rt_hw_interrupt_umask(AIC_IRQ_VECTOR(32));
        /* A masked PLIC completion may require timeout recovery. */
        rt_thread_mdelay(150);
        CHECK(rt_device_read(port, 0, rx, sizeof(rx)) == sizeof(rx));
        CHECK(!rt_memcmp(tx, rx, sizeof(tx)));
        CHECK(!rt_device_close(port));
    }
    return 0;
}
#endif

int main(void)
{
    rt_device_t rtc = rt_device_find("rtc");
    rt_device_t wdt = rt_device_find("wdt");
    struct rt_alarm_setup setup = { .flag = RT_ALARM_ONESHOT };
    time_t now = 1767225600;
    time_t readback = 0;
    rt_uint32_t seconds = 0;
    rt_uint32_t left;
    rt_alarm_t alarm;

#ifdef RT_USING_DM
#ifdef AIC_SOC_D13X
    const char *compatible = "thead,e907-clic";
    const int first = 0;
#else
    const char *compatible = "sifive,plic-1.0.0";
    const int first = 1;
#endif
    struct rt_ofw_node *node = rt_ofw_find_node_by_compatible(RT_NULL, compatible);
    CHECK(node != RT_NULL);
    struct rt_pic *pic = rt_pic_dynamic_cast(rt_ofw_data(node));
    rt_ofw_node_put(node);
    CHECK(pic && pic->irq_nr > 90 - first);
    CHECK(AIC_IRQ_VECTOR(first - 1) == -RT_EINVAL);
    CHECK(AIC_IRQ_VECTOR(first + pic->irq_nr) == -RT_EINVAL);
    for (int i = 0; i < pic->irq_nr; i++)
    {
        struct rt_pic_irq *irq = rt_pic_find_pirq(pic, AIC_IRQ_VECTOR(first + i));
        CHECK(irq && irq->hwirq == first + i);
    }
    CHECK(rt_dm_machine_reset == aic_machine_reset);
    rt_kprintf("PIC PASS %s\n", compatible);
#endif

#ifdef AIC_SOC_D13X
    for (int pin = 2; pin <= 5; pin++)
    {
        rt_ubase_t reg = AIC_GPIO_BASE + 3 * AIC_GPIO_GROUP_STRIDE + AIC_GPIO_PIN_CFG_OFFSET + pin * 4;
        CHECK((aic_read32(reg) & AIC_GPIO_PIN_FUNC_MASK) == 5);
    }
    for (int pin = 0; pin < 10; pin++)
    {
        rt_ubase_t reg = AIC_GPIO_BASE + 4 * AIC_GPIO_GROUP_STRIDE + AIC_GPIO_PIN_CFG_OFFSET + pin * 4;
        CHECK((aic_read32(reg) & AIC_GPIO_PIN_FUNC_MASK) == 5);
    }
#endif
    for (int i = 1; i <= 7; i++)
    {
        char name[] = "uart0";
        name[4] += i;
        CHECK(serial_check(name, 'A' + (i - 1) * 2, 0) == 0);
    }
#ifdef BSP_UART_DMA
    CHECK(!dma_loopback(1));
    CHECK(!dma_loopback(0));
    rt_kprintf("UART duplex and close PASS\n");
    static rt_align(64) rt_uint8_t src[6][64], dst[6][64];
    rt_uint32_t tickets[5], extra;
    for (int i = 0; i < 5; i++)
    {
        rt_memset(src[i], i + 1, 64);
        CHECK(!aic_dma_copy_start(dst[i], src[i], 64, &tickets[i]));
    }
    CHECK(aic_dma_copy_start(dst[5], src[5], 64, &extra) == -RT_EBUSY);
    /* Completed but unfinished copies must retain their reservations. */
    rt_thread_mdelay(10);
    CHECK(!serial_check("uart1", 'A', 1));
    for (int i = 0; i < 5; i++)
    {
        CHECK(!aic_dma_copy_finish(tickets[i], RT_TICK_PER_SECOND));
        CHECK(!rt_memcmp(src[i], dst[i], 64));
    }
    CHECK(!serial_check("uart1", 'A', 0));
    rt_hw_interrupt_mask(AIC_IRQ_VECTOR(32));
    CHECK(!serial_check("uart1", 'A', 0));
    rt_hw_interrupt_umask(AIC_IRQ_VECTOR(32));
    CHECK(!serial_check("uart1", 'A', 0));
    rt_kprintf("UART DMA and IRQ fallback PASS\n");
#endif
    rt_kprintf("UART PASS\n");
    CHECK(rtc && rt_device_control(rtc, RT_DEVICE_CTRL_RTC_SET_TIME, &now) == RT_EOK);
    CHECK(rt_device_control(rtc, RT_DEVICE_CTRL_RTC_GET_TIME, &readback) == RT_EOK);
    CHECK(readback == now || readback == now + 1);
    now = readback + 2;
    gmtime_r(&now, &setup.wktime);
    alarm = rt_alarm_create(fired, &setup);
    CHECK(alarm && rt_alarm_start(alarm) == RT_EOK);
    rt_thread_mdelay(3200);
    CHECK(alarms == 1);
    rt_alarm_delete(alarm);
    rt_kprintf("RTC PASS\n");

    CHECK(wdt && rt_device_open(wdt, RT_DEVICE_OFLAG_RDWR) == RT_EOK);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_SET_TIMEOUT, &seconds) == -RT_EINVAL);
    seconds = 2;
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_SET_TIMEOUT, &seconds) == RT_EOK);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_START, RT_NULL) == RT_EOK);
    rt_thread_mdelay(1200);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_GET_TIMELEFT, &left) == RT_EOK && left == 1);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_KEEPALIVE, RT_NULL) == RT_EOK);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_GET_TIMELEFT, &left) == RT_EOK && left == 2);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_STOP, RT_NULL) == RT_EOK);
    rt_thread_mdelay(2100);
    CHECK(rt_device_control(wdt, RT_DEVICE_CTRL_WDT_START, RT_NULL) == RT_EOK);
    rt_kprintf("WDT armed\n");
    rt_thread_mdelay(3000);
    rt_kprintf("FAIL watchdog did not reset\n");
    return -1;
}
