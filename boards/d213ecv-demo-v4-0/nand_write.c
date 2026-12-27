/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"
#include <drivers/mtd_nand.h>

#if BSP_W25N01GV_FIRST_BLOCK > 0
#if BSP_W25N01GV_FIRST_BLOCK != 924 || BSP_W25N01GV_LAST_BLOCK != 955
#error Unexpected scratch range
#endif
static rt_uint8_t expected[2112], actual[2112];
static void scratch_pattern(unsigned block, unsigned n)
{
    rt_memset(expected, 0xff, sizeof(expected));
    for (unsigned i = 0; i < 2048; i++)
    {
        expected[i] = (i * 17 + n * 29 + (i >> 8)) & 255;
    }
    rt_memcpy(expected, "D213-NAND-TEST", 14);
    expected[14] = n;
    expected[15] = block & 255;
    if (n % 2)
    {
        for (unsigned i = 4; i < 64; i += 16)
        {
            for (unsigned j = 0; j < 4; j++)
            {
                expected[2048 + i + j] = n + i + j;
            }
        }
    }
}
static int scratch_scan(rt_mtd_nand_t d, unsigned block, int blank)
{
    int corrected = 0;
    for (int n = 0; n < 64; n++)
    {
        int rc = rt_mtd_nand_read(d, block * 64 + n, actual, 2048, actual + 2048, 64);
        if (rc == -RT_MTD_EECC_CORRECT && !blank)
        {
            corrected++;
        }
        else if (rc)
        {
            return rc;
        }
        if (blank)
        {
            rt_memset(expected, 0xff, sizeof(expected));
        }
        else
        {
            scratch_pattern(block, n);
        }
        for (int i = 0; i < 2112; i++)
        {
            if (!blank && i >= 2048 && i != 2048 && (i % 16 < 4 || i % 16 > 7))
            {
                continue;
            }
            if (actual[i] != expected[i])
            {
                rt_kprintf("NAND %s mismatch page=%d byte=%d value=%02x\n", blank ? "blank" : "pattern", n, i, actual[i]);
                return -RT_EIO;
            }
        }
    }
    rt_kprintf("NAND %s 64/64 corrected=%d\n", blank ? "blank" : "verify", corrected);
    return 0;
}
static int scratch_neighbors(rt_mtd_nand_t d, unsigned block, rt_uint8_t *snapshot, int compare)
{
    for (unsigned i = 0; i < 128; i++)
    {
        unsigned neighbor = i < 64 ? block - 1 : block + 1;
        unsigned page = neighbor * 64 + i % 64;
        rt_uint8_t *saved = snapshot + i * 2112;
        int rc = rt_mtd_nand_read(d, page, actual, 2048, actual + 2048, 64);
        if (rc && rc != -RT_MTD_EECC_CORRECT)
        {
            rt_kprintf("Neighbor page=%u read rc=%d\n", page, rc);
            return rc;
        }
        if (!compare)
        {
            rt_memcpy(saved, actual, 2112);
        }
        else if (rt_memcmp(saved, actual, 2112))
        {
            rt_kprintf("Neighbor mismatch page=%u\n", page);
            return -RT_EIO;
        }
    }
    if (compare)
    {
        rt_kprintf("Neighbors %u/%u unchanged 128/128\n", block - 1, block + 1);
    }
    return 0;
}
static int scratch_erase(rt_mtd_nand_t d, unsigned block)
{
    unsigned used = 0, corrected = 0;
    for (unsigned n = 0; n < 64; n++)
    {
        int rc = rt_mtd_nand_read(d, block * 64 + n, actual, 2048, actual + 2048, 64);
        if (rc == -RT_MTD_EECC_CORRECT)
        {
            corrected++;
        }
        else if (rc)
        {
            return rc;
        }
        for (unsigned j = 0; j < 2112; j++)
        {
            if (actual[j] != 0xff)
            {
                used++;
                break;
            }
        }
    }
    rt_kprintf("NAND erase block=%u nonblank=%u/64 corrected=%u\n", block, used, corrected);
    int rc = rt_mtd_nand_erase_block(d, block);
    if (rc)
    {
        rt_kprintf("NAND erase rc=%d\n", rc);
        return rc;
    }
    return scratch_scan(d, block, 1);
}
static int scratch_program(rt_mtd_nand_t d, unsigned block)
{
    for (unsigned n = 0; n < 64; n++)
    {
        scratch_pattern(block, n);
        int rc = rt_mtd_nand_write(d, block * 64 + n, expected, 2048, n % 2 ? expected + 2048 : RT_NULL, n % 2 ? 64 : 0);
        if (rc)
        {
            rt_kprintf("NAND program page=%u rc=%d\n", n, rc);
            return rc;
        }
    }
    rt_kprintf("NAND program 64/64\n");
    return scratch_scan(d, block, 0);
}
static int nandrw(int argc, char **argv)
{
    rt_mtd_nand_t d = (void *)rt_device_find("nand0");
    struct rt_spi_device *spi = (void *)rt_device_find("spi00");
    int cycle = argc == 3 && !rt_strcmp(argv[1], "cycle");
    int erase = argc == 3 && !rt_strcmp(argv[1], "erase");
    int write = argc == 3 && !rt_strcmp(argv[1], "write");
    int clean = argc == 3 && !rt_strcmp(argv[1], "clean");
    int verify = argc == 3 && !rt_strcmp(argv[1], "verify");
    int survey = argc == 2 && !rt_strcmp(argv[1], "survey");
    if (!cycle && !erase && !write && !clean && !verify && !survey && argc != 1)
    {
        return -RT_EINVAL;
    }
    if (!spi || !d || rt_mtd_nand_read_id(d) != 0xefaa21)
    {
        return -RT_EIO;
    }
    if (survey)
    {
        int used = 0, empty = 0, errors = 0;
        for (unsigned i = 916; i < 1024; i++)
        {
            unsigned nonempty = 0, corrected = 0, unstable = 0, oob = 0;
            int rc = rt_mtd_nand_check_block(d, i);
            for (unsigned n = 0; !rc && n < 64; n++)
            {
                rc = rt_mtd_nand_read(d, i * 64 + n, actual, 2048, actual + 2048, 64);
                if (rc == -RT_MTD_EECC_CORRECT)
                {
                    corrected++;
                    rc = 0;
                }
                if (rc)
                {
                    break;
                }
                if (n == 0)
                {
                    rc = rt_mtd_nand_read(d, i * 64, expected, 63, RT_NULL, 0);
                    if (rc == -RT_MTD_EECC_CORRECT)
                    {
                        rc = 0;
                    }
                    if (rc)
                    {
                        break;
                    }
                    unstable = !!rt_memcmp(expected, actual, 63);
                }
                for (int j = 0; j < 2048; j++)
                {
                    if (actual[j] != 255)
                    {
                        nonempty++;
                        break;
                    }
                }
                for (int j = 2048; j < 2112; j++)
                {
                    if (actual[j] != 255)
                    {
                        oob++;
                        break;
                    }
                }
            }
            if (rc || unstable || corrected)
            {
                errors++;
            }
            else if (nonempty || oob)
            {
                used++;
            }
            else
            {
                empty++;
            }
            rt_kprintf("%u data=%u oob=%u ecc=%u mismatch=%u rc=%d\n", i, nonempty, oob, corrected, unstable, rc);
            rt_thread_mdelay(1);
        }
        rt_kprintf("survey 916..1023 used=%d blank=%d suspect=%d\n", used, empty, errors);
        return 0;
    }
    if (argc == 1)
    {
        int available = 0;
        for (unsigned i = 924; i <= 955; i++)
        {
            int rc = rt_mtd_nand_check_block(d, i);
            if (!rc)
            {
                rc = scratch_scan(d, i, 1);
            }
            rt_kprintf("block=%u %s rc=%d\n", i, rc ? "SKIP" : "BLANK", rc);
            if (!rc)
            {
                available++;
                break;
            }
        }
        return available ? 0 : -RT_ENOSPC;
    }
    unsigned block;
    for (block = 924; block <= 955; block++)
    {
        char str[8];
        rt_snprintf(str, sizeof(str), "%u", block);
        if (!rt_strcmp(argv[2], str))
        {
            break;
        }
    }
    if (block > 955)
    {
        return -RT_EINVAL;
    }
    rt_kprintf("NAND scratch block %u offset %08x\n", block, block * 131072);
    for (unsigned reg = 0xa0; reg <= 0xc0; reg += 16)
    {
        rt_uint8_t cmd[] = { 0x0f, reg }, val;
        if (rt_spi_send_then_recv(spi, cmd, 2, &val, 1))
        {
            return -RT_EIO;
        }
        rt_kprintf("reg %02x=%02x\n", reg, val);
    }
    int rc = rt_mtd_nand_check_block(d, block);
    if (rc)
    {
        rt_kprintf("NAND marker check failed rc=%d\n", rc);
        return rc;
    }
    if (verify)
    {
        return scratch_scan(d, block, 0);
    }
    if (write || clean)
    {
        rc = scratch_scan(d, block, write);
        if (rc)
        {
            return rc;
        }
    }
    rt_uint8_t *snapshot = rt_malloc(128 * 2112);
    if (!snapshot)
    {
        return -RT_ENOMEM;
    }
    rc = scratch_neighbors(d, block, snapshot, 0);
    if (!rc)
    {
        if (cycle || erase || clean)
        {
            rc = scratch_erase(d, block);
        }
        if (!rc && (cycle || write))
        {
            rc = scratch_program(d, block);
        }
        int check = scratch_neighbors(d, block, snapshot, 1);
        if (!rc)
        {
            rc = check;
        }
    }
    rt_free(snapshot);
    rt_kprintf("NAND %s block=%u rc=%d\n", argv[1], block, rc);
    return rc;
}
MSH_CMD_EXPORT(nandrw, Scan or erase write cycle verify clean block 924 through 955);
#endif
