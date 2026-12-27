/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"
#include <drivers/mtd_nand.h>

static int nandtest(void)
{
    struct rt_mtd_nand_device *d = (void *)rt_device_find("nand0");
    static rt_uint8_t buf[2048], oob[64];
    if (!d)
    {
        return -1;
    }
    int ret = rt_mtd_nand_read(d, 768, buf, 2048, oob, 64);
    rt_kprintf(
        "NAND id=%x page rc=%d FIT=%02x%02x%02x%02x marker=%02x check=%d\n",
        rt_mtd_nand_read_id(d), ret, buf[0], buf[1], buf[2], buf[3], oob[0],
        rt_mtd_nand_check_block(d, 12));
    if (rt_mtd_nand_read(d, 65536, buf, 1, 0, 0) != -RT_EINVAL ||
        rt_mtd_nand_read(d, 0, buf, 2049, 0, 0) != -RT_EINVAL)
    {
        return -2;
    }
    return ret;
}
MSH_CMD_EXPORT(nandtest, Read OS header and spare area);
static int nanddma(void)
{
    static rt_uint8_t ref[2112], actual[2112];
    struct rt_mtd_nand_device *d = (void *)rt_device_find("nand0");
    if (!d || rt_mtd_nand_read(d, 768, ref, 2048, ref + 2048, 64))
    {
        return -1;
    }
    rt_memset(actual, 0, sizeof(actual));

    int ret = rt_mtd_nand_read(d, 768, actual, 2048, actual + 2048, 64);

    unsigned i = 0;
    while (i < sizeof(ref) && actual[i] == ref[i])
    {
        i++;
    }
    rt_kprintf("NAND DMA rc=%d matching prefix=%u/2112\n", ret, i);
    return ret ? ret : (i == sizeof(ref) ? 0 : -1);
}
MSH_CMD_EXPORT(nanddma, Compare two DMA reads of the OS header);
int nandcheck(void)
{
    static rt_uint8_t ref[2112], data[2050], spare[66];
    const int sizes[] = { 1, 63, 64, 65, 127, 128, 129, 511, 512, 513, 2047, 2048 };
    struct rt_mtd_nand_device *d = (void *)rt_device_find("nand0");
    int corrected = 0, count = 0;
    if (!d || rt_mtd_nand_read_id(d) != 0xefaa21 || rt_mtd_nand_check_block(d, 12))
    {
        return -1;
    }
    if (rt_mtd_nand_read(d, 65536, data, 1, 0, 0) != -RT_EINVAL || rt_mtd_nand_read(d, 0, data, 2049, 0, 0) != -RT_EINVAL ||
        rt_mtd_nand_read(d, 0, 0, 0, spare, 65) != -RT_EINVAL)
    {
        return -2;
    }
    for (int page = 768; page < 776; page++)
    {
        int rc = rt_mtd_nand_read(d, page, ref, 2048, ref + 2048, 64);
        if (rc == -RT_MTD_EECC_CORRECT)
        {
            corrected++;
        }
        else if (rc)
        {
            return rc;
        }
        if (page == 768 && rt_memcmp(ref, "\xd0\x0d\xfe\xed", 4))
        {
            return -3;
        }
        for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
        {
            int len = sizes[i], oob = 62 + i % 3;
            rt_memset(data, 0xa5, sizeof(data));
            rt_memset(spare, 0x5a, sizeof(spare));
            rc = rt_mtd_nand_read(d, page, data + 1, len, spare + 1, oob);
            if (rc == -RT_MTD_EECC_CORRECT)
            {
                corrected++;
            }
            else if (rc)
            {
                return rc;
            }
            if (data[0] != 0xa5 || data[len + 1] != 0xa5 || spare[0] != 0x5a || spare[oob + 1] != 0x5a ||
                rt_memcmp(ref, data + 1, len) || rt_memcmp(ref + 2048, spare + 1, oob))
            {
                rt_kprintf("NAND mismatch page=%d len=%d oob=%d\n", page, len, oob);
                return -4;
            }
            count++;
        }
    }
    rt_kprintf("NAND FIT FIFO/DMA guards=%d/96 corrected reads=%d\n", count, corrected);
    return 0;
}
MSH_CMD_EXPORT(nandcheck, Read only NAND boundary checks);

static void check_result(void)
{
    int rc = nandcheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.spinand.ro", RT_NULL, RT_NULL, 30);
