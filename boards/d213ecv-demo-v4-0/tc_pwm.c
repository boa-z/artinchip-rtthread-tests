/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

int pwmcheck(void)
{
    struct rt_device_pwm *pwm = (void *)rt_device_find("pwm0");
    struct rt_pwm_configuration saved = { .channel = 3 }, cfg = { .channel = 3 };
    if (!pwm || rt_pwm_get(pwm, &saved) || !saved.period)
    {
        return -1;
    }
    int rc = rt_pwm_set(pwm, 3, 19, 0) != -RT_EINVAL || rt_pwm_set(pwm, 3, 50000, 50001) != -RT_EINVAL ||
             rt_pwm_set(pwm, 3, 2684354561U, 0) != -RT_EINVAL;
    unsigned widths[] = { 0, 12509, 50000 };
    for (int i = 0; !rc && i < 3; i++)
    {
        rc = rt_pwm_set(pwm, 3, 50009, widths[i]) || rt_pwm_get(pwm, &cfg) ||
             cfg.period != 50000 || cfg.pulse != widths[i] / 10 * 10;
        rt_thread_mdelay(200);
    }
    int restored = rt_pwm_set(pwm, 3, saved.period, saved.pulse);
    rt_kprintf("PWM bounds and duty rc=%d restore=%d\n", rc, restored);
    return rc || restored ? -2 : 0;
}
MSH_CMD_EXPORT(pwmcheck, Backlight duty and limits);

static void check_result(void)
{
    int rc = pwmcheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.pwm", RT_NULL, RT_NULL, 30);
