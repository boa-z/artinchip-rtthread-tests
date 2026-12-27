/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static void bustest(void)
{
    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find("i2c3");
    rt_uint8_t addr[] = { 0x81, 0x40 }, data[5] = { 0 };
    struct rt_i2c_msg m[] = { { 0x5d, 0, 2, addr }, { 0x5d, RT_I2C_RD, 4, data } };
    int ret;
    if (!bus)
    {
        return;
    }
    ret = rt_i2c_transfer(bus, m, 2);
    rt_kprintf("GT911 combined %d product %s\n", ret, data);
}
MSH_CMD_EXPORT(bustest, Read GT911 ID);
int i2ccheck(void)
{
    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find("i2c3");
    rt_uint8_t addr[] = { 0x81, 0x40 }, data[5] = { 0 };
    struct rt_i2c_msg probe = { 0x14, RT_I2C_RD, 1, data };
    struct rt_i2c_msg m[] = { { 0x5d, 0, 2, addr }, { 0x5d, RT_I2C_RD, 4, data } };
    if (!bus)
    {
        return -1;
    }
    int nack = rt_i2c_transfer(bus, &probe, 1);
    int i;
    for (i = 0; i < 32; i++)
    {
        rt_memset(data, 0, sizeof(data));
        if (rt_i2c_transfer(bus, m, 2) != 2 || rt_memcmp(data, "911", 3))
        {
            break;
        }
    }
    rt_kprintf("I2C alternate address rc=%d GT911=%s combined=%d/32\n", nack, data, i);
    return nack == -RT_EIO && i == 32 ? 0 : -2;
}
MSH_CMD_EXPORT(i2ccheck, NACK recovery and GT911 repeated start);

static void check_result(void)
{
    int rc = i2ccheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.i2c3", RT_NULL, RT_NULL, 30);
