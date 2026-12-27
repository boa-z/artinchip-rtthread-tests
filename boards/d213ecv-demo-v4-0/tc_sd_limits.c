/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

int sdlimits(void)
{
    rt_device_t dev = rt_device_find("sd0");
    static rt_uint8_t ref[17 * 512], readback[17 * 512 + 2];
    const unsigned lengths[] = { 1, 2, 7, 8, 9, 15, 16, 17 };
    int checked = 0;
    if (!dev || rt_device_open(dev, RT_DEVICE_OFLAG_RDONLY))
    {
        return -1;
    }
    for (int n = 0; n < 17; n++)
    {
        if (rt_device_read(dev, n, ref + n * 512, 1) != 1)
        {
            goto done;
        }
    }
    for (int i = 0; i < 64; i++)
    {
        unsigned blocks = lengths[i % 8], size = blocks * 512;
        rt_memset(readback, 0xa5, sizeof(readback));
        if (rt_device_read(dev, 0, readback + 1, blocks) != blocks || readback[0] != 0xa5 ||
            readback[1 + size] != 0xa5 || rt_memcmp(ref, readback + 1, size))
        {
            break;
        }
        checked++;
    }
done:
    rt_device_close(dev);
    rt_kprintf("SD unaligned 1..17 blocks guards=%d/64\n", checked);
    return checked == 64 ? 0 : -2;
}
MSH_CMD_EXPORT(sdlimits, Test SD request splitting);

static void check_result(void)
{
    int rc = sdlimits();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.sdcard.limits", RT_NULL, RT_NULL, 30);
