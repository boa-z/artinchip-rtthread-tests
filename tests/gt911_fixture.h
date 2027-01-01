/* SPDX-License-Identifier: Apache-2.0 */
/* QEMU only. Both machine models hard-code falling edges at board creation.
 * Change only the simulated panel's trigger bits before the probe reads them. */
#ifndef GT911_MODE
#define GT911_MODE 1
#endif
#define GT911_CONFIG_ERROR 4

#if GT911_MODE != 1
rt_ssize_t __real_rt_i2c_transfer(struct rt_i2c_bus_device *, struct rt_i2c_msg *, rt_uint32_t);

rt_ssize_t __wrap_rt_i2c_transfer(struct rt_i2c_bus_device *bus, struct rt_i2c_msg *msgs, rt_uint32_t n)
{
    static int configured;

    if (!configured && n == 2 && msgs[0].len == 2 && msgs[0].addr == 0x5d &&
        msgs[0].buf[0] == 0x80 && (msgs[0].buf[1] == 0x4d || msgs[0].buf[1] == 0x47))
    {
        rt_uint8_t data[188] = {0x80, 0x47};
        struct rt_i2c_msg read[] = {
            {0x5d, RT_I2C_WR, 2, data},
            {0x5d, RT_I2C_RD, 186, data + 2},
        };
        struct rt_i2c_msg write = {0x5d, RT_I2C_WR, sizeof(data), data};

        if (GT911_MODE == GT911_CONFIG_ERROR || __real_rt_i2c_transfer(bus, read, 2) != 2)
        {
            return -RT_EIO;
        }
        data[8] = (data[8] & ~3) | GT911_MODE;
        data[186] = 0;
        for (int i = 2; i < 186; ++i)
        {
            data[186] -= data[i];
        }
        data[187] = 1;
        if (__real_rt_i2c_transfer(bus, &write, 1) != 1)
        {
            return -RT_EIO;
        }
        configured = 1;
    }
    return __real_rt_i2c_transfer(bus, msgs, n);
}
#endif

static int check_trigger(rt_base_t irq)
{
    static const int trigger[] = {1, 0, 2, 3};
    rt_ubase_t cfg = AIC_GPIO_BASE + AIC_GPIO_PIN_CFG_OFFSET + 4 * irq;

    return GT911_MODE < GT911_CONFIG_ERROR &&
           ((aic_read32(cfg) & AIC_GPIO_PIN_IRQ_MASK) >> AIC_GPIO_PIN_IRQ_SHIFT) == trigger[GT911_MODE];
}
