/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

int keyadc(void)
{
    rt_adc_device_t adc = (rt_adc_device_t)rt_device_find("adc0");
    rt_uint32_t sample;
    if (!adc)
    {
        return -RT_ENOSYS;
    }
    int ret = rt_adc_enable(adc, BSP_GPAI_CHANNEL);
    if (ret)
    {
        return ret;
    }
    rt_kprintf("KEYADC PA6 (raw 12-bit):");
    for (int i = 0; i < 8; i++)
    {
        rt_thread_mdelay(10);
        ret = adc->ops->convert(adc, BSP_GPAI_CHANNEL, &sample);
        if (ret)
        {
            break;
        }
        rt_kprintf(" %u", sample);
    }
    rt_adc_disable(adc, BSP_GPAI_CHANNEL);
    rt_kprintf(" rc=%d\n", ret);
    return ret;
}
MSH_CMD_EXPORT(keyadc, Sample the J15 powered key ladder);

static void check_result(void)
{
    int rc = keyadc();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.keyadc", RT_NULL, RT_NULL, 30);
