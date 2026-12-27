/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

#include "aic_ge.h"
rt_align(64) static rt_uint16_t src[64 * 128], dst[64 * 128];
int getest(void)
{
    for (int i = 0; i < 8192; i++)
    {
        src[i] = i * 73;
        dst[i] = 0x55aa;
    }
    if (aic_ge_rgb565(dst + 32, 0, 128, 64, 64, 0xff00ff00))
    {
        return -1;
    }
    for (int i = 0; i < 8192; i++)
    {
        if (dst[i] != ((i % 128 >= 32 && i % 128 < 96) ? 0x07e0 : 0x55aa))
        {
            return -2;
        }
    }
    if (aic_ge_rgb565(dst + 32, src + 32, 128, 64, 64, 0))
    {
        return -3;
    }
    for (int i = 0; i < 8192; i++)
    {
        if (dst[i] != ((i % 128 >= 32 && i % 128 < 96) ? src[i] : 0x55aa))
        {
            return -4;
        }
    }
    if (aic_ge_rgb565(dst + 1, src, 128, 64, 64, 0) != -RT_EINVAL || aic_ge_rgb565(dst, dst, 128, 64, 64, 0) != -RT_EINVAL || aic_ge_rgb565(dst, src, 128, 0, 1, 0) != -RT_EINVAL)
    {
        return -5;
    }
    rt_kprintf("GE RGB565 fill, copy, stride and guards PASS\n");
    return 0;
}
MSH_CMD_EXPORT(getest, Test GE);

static void check_result(void)
{
    int rc = getest();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.ge", RT_NULL, RT_NULL, 30);
