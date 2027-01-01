/* SPDX-License-Identifier: Apache-2.0 */
/* QEMU only: sets the RTC and intentionally expires the watchdog. */
#include <rtdevice.h>
#include <drivers/dev_alarm.h>
#include <aic_soc.h>
#include <aic_gpio_reg.h>

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("FAIL line %d\n", __LINE__); return -1; } } while (0)

static volatile unsigned int alarms;

static void fired(rt_alarm_t alarm, time_t when)
{
    alarms++;
}

static int serial_check(const char *name, char token)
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
    CHECK(rt_device_write(port, 0, tx, sizeof(tx)) == sizeof(tx));
    for (int i = 0; i < 100 && received < sizeof(rx); i++)
    {
        rt_ssize_t len = rt_device_read(port, 0, rx + received, sizeof(rx) - received);
        CHECK(len >= 0);
        received += len;
        rt_thread_mdelay(10);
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
        CHECK(serial_check(name, 'A' + (i - 1) * 2) == 0);
    }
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
