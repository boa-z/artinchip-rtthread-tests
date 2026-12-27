/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

#include <drivers/dev_alarm.h>
static volatile int alarm_count;
static volatile time_t alarm_time;
static void fired(rt_alarm_t alarm, time_t when)
{
    alarm_time = when;
    alarm_count++;
}
int rtccheck(void)
{
    struct rt_alarm_setup setup = { .flag = RT_ALARM_ONESHOT };
    rt_device_t rtc = rt_device_find("rtc");
    time_t now;
    if (!rtc || rt_device_control(rtc, RT_DEVICE_CTRL_RTC_GET_TIME, &now))
    {
        return -1;
    }
    time_t target = now + 3;
    gmtime_r(&target, &setup.wktime);
    alarm_count = 0;
    alarm_time = 0;
    rt_alarm_t alarm = rt_alarm_create(fired, &setup);
    if (!alarm)
    {
        return -2;
    }
    int rc = rt_alarm_start(alarm);
    if (!rc)
    {
        rt_thread_mdelay(4200);
    }
    rt_alarm_delete(alarm);
    rt_kprintf("RTC start=%d target=%u callback=%u count=%d\n", rc, (unsigned)target, (unsigned)alarm_time, alarm_count);
    return !rc && alarm_count == 1 && alarm_time >= target && alarm_time <= target + 1 ? 0 : -3;
}
MSH_CMD_EXPORT(rtccheck, RTC one shot);

static void check_result(void)
{
    int rc = rtccheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.rtc", RT_NULL, RT_NULL, 30);
