/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"
#include <drivers/misc.h>

/* Manual only. Disconnect SPI1 peripherals. For loopback bridge PB.9 to PB.10. */
static int spicheck(int argc, char **argv)
{
    static struct rt_spi_device spi;
    static rt_uint8_t tx[2115], rx[2115];
    const unsigned lengths[] = { 1, 63, 64, 65, 128, 2047, 2048, 2113 };
    int loop = argc == 2 && !rt_strcmp(argv[1], "loop");
    int done = 0;
    if (argc != 1 && !loop)
    {
        return -RT_EINVAL;
    }
    int rc = rt_spi_bus_attach_device(&spi, "spi10", "spi1", RT_NULL);
    if (rc)
    {
        return rc;
    }
    struct rt_spi_configuration invalid = { .data_width = 16, .max_hz = 1000000 };
    if (rt_spi_configure(&spi, &invalid) != -RT_EINVAL)
    {
        rt_spi_bus_detach_device(&spi);
        return -RT_ERROR;
    }
    for (unsigned i = 0; i < sizeof(tx); i++)
    {
        tx[i] = (i * 73 + 11) & 255;
    }
    for (unsigned mode = 0; mode < 4; mode++)
    {
        struct rt_spi_configuration cfg = { .data_width = 8, .max_hz = 1000000, .mode = mode | RT_SPI_MSB };
        rc = rt_spi_configure(&spi, &cfg);
        if (rc)
        {
            break;
        }
        for (unsigned i = 0; i < RT_ARRAY_SIZE(lengths); i++)
        {
            unsigned len = lengths[i];
            rt_memset(rx, 0xa5, sizeof(rx));
            if (rt_spi_send(&spi, tx + 1, len) != len || rt_spi_recv(&spi, rx + 1, len) != len ||
                rx[0] != 0xa5 || rx[len + 1] != 0xa5)
            {
                rc = -RT_EIO;
                break;
            }
            if (loop)
            {
                for (unsigned j = 1; j <= len; j++)
                {
                    if (rx[j] != 0xff)
                    {
                        rc = -RT_EIO;
                        break;
                    }
                }
                if (rc)
                {
                    break;
                }
            }
            if (rt_spi_transfer(&spi, tx + 1, rx + 1, len) != len || rx[0] != 0xa5 || rx[len + 1] != 0xa5 ||
                (loop && rt_memcmp(tx + 1, rx + 1, len)))
            {
                rc = -RT_EIO;
                break;
            }
            /* Exercise the DMA-to-FIFO transition while CS stays asserted. */
            if (rt_spi_send_then_recv(&spi, tx + 1, len, rx + 1, 1) != RT_EOK ||
                (loop && rx[1] != 0xff))
            {
                rc = -RT_EIO;
                break;
            }
            done++;
        }
        if (rc)
        {
            break;
        }
    }
    int detach = rt_spi_bus_detach_device(&spi);
    rt_kprintf("SPI1 modes 0..3 loop=%d %d/32 rc=%d detach=%d\n", loop, done, rc, detach);
    return rc ? rc : detach;
}
MSH_CMD_EXPORT(spicheck, SPI1 transport or loop with PB.9 connected to PB.10);
