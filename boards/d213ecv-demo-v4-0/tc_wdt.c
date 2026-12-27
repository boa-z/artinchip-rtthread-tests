/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

#include <riscv_timer.h>
int wdtcheck(void)
{
    rt_device_t w = rt_device_find("wdt");
    rt_uint32_t limit = 5, actual = 0, left = 0, fed = 0, old = 0, zero = 0;
    if (!w || w->ref_count || (HWREG32(0x19000000) & 1) || rt_device_open(w, RT_DEVICE_OFLAG_RDWR))
    {
        return -1;
    }
    int rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_GET_TIMEOUT, &old);
    if (!rc && rt_device_control(w, RT_DEVICE_CTRL_WDT_SET_TIMEOUT, &zero) != -RT_EINVAL)
    {
        rc = -2;
    }
    if (!rc)
    {
        rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_SET_TIMEOUT, &limit);
    }
    if (!rc)
    {
        rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_GET_TIMEOUT, &actual);
    }
    if (!rc)
    {
        rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_START, RT_NULL);
    }
    if (!rc)
    {
        rt_thread_mdelay(1200);
    }
    if (!rc)
    {
        rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_GET_TIMELEFT, &left);
    }
    unsigned before = HWREG32(0x19000004);
    if (!rc)
    {
        rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_KEEPALIVE, RT_NULL);
    }
    unsigned immediate = HWREG32(0x19000004);
    rt_uint64_t query = riscv_timer_rdtime();
    if (!rc)
    {
        rc = rt_device_control(w, RT_DEVICE_CTRL_WDT_GET_TIMELEFT, &fed);
    }
    query = riscv_timer_rdtime() - query;
    unsigned after = HWREG32(0x19000004);
    rt_thread_mdelay(1);
    unsigned later = HWREG32(0x19000004);
    int stop = rt_device_control(w, RT_DEVICE_CTRL_WDT_STOP, RT_NULL);
    int restore = rt_device_control(w, RT_DEVICE_CTRL_WDT_SET_TIMEOUT, &old);
    int closed = rt_device_close(w);
    rt_kprintf("WDOG_CNT before=%u immediate=%u after_query=%u later=%u query_us=%u\n", before, immediate, after, later, (unsigned)(query / (BSP_CLINT_FREQ / 1000000)));
    rt_kprintf("WDT rc=%d limit=%u left=%u fed=%u stop=%d restore=%d\n", rc, actual, left, fed, stop, restore);
    return !rc && !stop && !restore && !closed && actual == 5 && left == 4 && fed == 5 && !(HWREG32(0x19000000) & 1) ? 0 : -3;
}
MSH_CMD_EXPORT(wdtcheck, Exercise idle watchdog);

static void check_result(void)
{
    int rc = wdtcheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.wdt", RT_NULL, RT_NULL, 30);
