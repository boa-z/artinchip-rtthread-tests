/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

int sdcheck(int argc, char **argv)
{
    rt_device_t d = rt_device_find("sd0");
    if (!d)
    {
        rt_kprintf("sd0 missing, check boot SD CMD log\n");
        return -1;
    }
    int rc = rt_device_open(d, RT_DEVICE_OFLAG_RDONLY);
    if (rc)
    {
        rt_kprintf("sd0 open=%d\n", rc);
        return rc;
    }
    rt_uint8_t *raw = rt_malloc(4098);
    int ok = 0;
    if (raw)
    {
        raw[0] = 0xa5;
        raw[4097] = 0x5a;
        if (rt_device_read(d, 0, raw + 1, 8) == 8 && raw[0] == 0xa5 &&
            raw[4097] == 0x5a)
        {
            rt_uint8_t block[512];
            for (; ok < 8; ok++)
            {
                if (rt_device_read(d, ok, block, 1) != 1 ||
                    rt_memcmp(block, raw + 1 + ok * 512, 512))
                {
                    break;
                }
            }
        }
        rt_free(raw);
    }

    rt_device_close(d);
    rt_kprintf("SD unaligned read %d/8\n", ok);
    return ok == 8 ? 0 : -1;
}
MSH_CMD_EXPORT(sdcheck, Compare single and multi - sector reads);

static void check_result(void)
{
    int rc = sdcheck(0, RT_NULL);
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.sdcard", RT_NULL, RT_NULL, 30);
