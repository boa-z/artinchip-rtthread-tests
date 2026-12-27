/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static int filter_case(rt_device_t dev, unsigned format)
{
    struct rt_can_filter_item item = {
        .id = (format & 1) ? 0x1abc1234 : 0x450,
        .ide = format & 1,
        .rtr = format >> 1,
        .mask = (format & 1) ? RT_CAN_EXT_ID_MASK : 0x7f0,
        .hdr_bank = -1,
    };
    struct rt_can_filter_config filter = { .count = 1, .actived = 1, .items = &item };
    struct rt_can_msg tx = { .id = item.id, .ide = item.ide, .rtr = item.rtr, .len = 2, .data = { 9, 8 } };
    item.hdr_bank = 1;
    if (rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter) != -RT_EINVAL)
    {
        return -5;
    }
    item.hdr_bank = -1;
    item.mode = RT_CAN_MODE_LIST;
    if (rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter) != -RT_EINVAL)
    {
        return -6;
    }
    item.mode = RT_CAN_MODE_MASK;
    int rc = rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter);
    if (rc || item.hdr_bank != 0)
    {
        return -1;
    }
    if (rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter) != -RT_EBUSY)
    {
        return -7;
    }
    /* The bank must survive reconfiguration. */
    rc = rt_device_control(dev, RT_CAN_CMD_SET_BAUD, (void *)(rt_ubase_t)CAN500kBaud);
    if (rc)
    {
        return rc;
    }
    rt_thread_mdelay(5);
    for (unsigned n = 0; n < 4; n++)
    {
        struct rt_can_msg rx = { .hdr_index = -1 };
        tx.id = item.id;
        tx.rtr = item.rtr;
        tx.ide = item.ide;
        if (n == 0)
        {
            tx.id ^= 0x10;
        }
        if (n == 1)
        {
            tx.rtr ^= 1;
        }
        if (n == 2)
        {
            tx.ide ^= 1;
            /* Match the SFF ID and RTR comparison bits even on EFF. */
            tx.id = item.ide ? item.id >> 18 : ((rt_uint32_t)item.id << 18) | ((rt_uint32_t)item.rtr << 17);
        }
        if (n == 3 && !item.ide)
        {
            tx.id |= 7;
        }
        if (rt_device_write(dev, 0, &tx, sizeof(tx)) != sizeof(tx))
        {
            return -2;
        }
        rt_thread_mdelay(3);
#ifdef RT_CAN_USING_HDR
        if (n == 3)
        {
            rx.hdr_index = 0;
        }
#endif
        int got = rt_device_read(dev, 0, &rx, sizeof(rx));
        if (n < 3 && got != 0)
        {
            return -3;
        }
        if (n == 3 && (got != sizeof(rx) || rx.id != tx.id || rx.ide != tx.ide || rx.rtr != tx.rtr))
        {
            return -4;
        }
    }
    filter.actived = 0;
    return rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter);
}

static int reopen_case(rt_device_t dev)
{
    struct rt_can_filter_item item = { .id = 0x456, .mask = RT_CAN_STD_ID_MASK, .hdr_bank = -1 };
    struct rt_can_filter_config filter = { .count = 1, .actived = 1, .items = &item };
    struct rt_can_msg tx = { .id = 0x321, .len = 1, .data = { 0x5a } };
    struct rt_can_msg rx = { .hdr_index = -1 };

    /* Stop/start retains the bank. Only last close releases it. */
    if (rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter) ||
        rt_device_control(dev, RT_CAN_CMD_START, RT_NULL) ||
        rt_device_control(dev, RT_CAN_CMD_START, (void *)RT_TRUE))
    {
        return -8;
    }
    rt_thread_mdelay(5);
    if (rt_device_write(dev, 0, &tx, sizeof(tx)) != sizeof(tx) ||
        rt_device_read(dev, 0, &rx, sizeof(rx)) != 0)
    {
        return -9;
    }
    if (rt_device_close(dev) || rt_device_open(dev, RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_INT_TX))
    {
        return -10;
    }
    /* No START or SET_MODE here: exercise the actual reopen path. */
    rt_thread_mdelay(5);
    if (rt_device_write(dev, 0, &tx, sizeof(tx)) != sizeof(tx) ||
        rt_device_read(dev, 0, &rx, sizeof(rx)) != sizeof(rx) ||
        rx.id != tx.id || rx.len != 1 || rx.data[0] != tx.data[0])
    {
        return -11;
    }
    return rt_device_control(dev, RT_CAN_CMD_SET_FILTER, &filter);
}

static int canfilter(void)
{
    for (int n = 0; n < 2; n++)
    {
        rt_device_t dev = rt_device_find(n ? "can1" : "can0");
        if (!dev || dev->ref_count || rt_device_open(dev, RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_INT_TX))
        {
            return -1;
        }
        int rc = rt_device_control(dev, RT_CAN_CMD_SET_MODE, (void *)(rt_ubase_t)RT_CAN_MODE_LOOPBACK);
        int done = 0;
        while (!rc && done < 4)
        {
            rc = filter_case(dev, done);
            if (!rc)
            {
                done++;
            }
        }
        if (!rc)
        {
            rc = reopen_case(dev);
            if (!dev->ref_count)
            {
                return rc;
            }
        }
        int restore = rt_device_control(dev, RT_CAN_CMD_SET_MODE, (void *)(rt_ubase_t)RT_CAN_MODE_NORMAL);
        int close = rt_device_close(dev);
        rt_kprintf("can%d filter %d/4 rc=%d restore=%d close=%d\n", n, done, rc, restore, close);
        if (rc || restore || close)
        {
            return -1;
        }
    }
    return 0;
}
MSH_CMD_EXPORT(canfilter, Check single CAN acceptance bank);

static void check_filter(void)
{
    int rc = canfilter();
    uassert_int_equal(rc, RT_EOK);
}
static void testcase(void)
{
    UTEST_UNIT_RUN(check_filter);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.can.filter", RT_NULL, RT_NULL, 30);
