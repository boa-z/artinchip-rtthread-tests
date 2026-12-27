/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static void canstat(int n)
{
    struct rt_can_status st;
    rt_device_t dev = rt_device_find(n ? "can1" : "can0");
    if (dev && !rt_device_control(dev, RT_CAN_CMD_GET_STATUS, &st))
    {
        rt_kprintf("can%d state=%u rxerr=%u txerr=%u\n", n, st.errcode, st.rcverrcnt, st.snderrcnt);
    }
}
int cantest(int argc, char **argv)
{
    int bus = argc > 1 && !rt_strcmp(argv[1], "bus");
    int high = argc > 1 && !rt_strcmp(argv[1], "high");
    rt_device_t dev[2] = { rt_device_find("can0"), rt_device_find("can1") };
    int opened = 0, total = 0;
    int rounds = argc > 2 && !rt_strcmp(argv[2], "stress") ? 100 : 1;
    for (int n = 0; n < 2; n++)
    {
        if (!dev[n] || dev[n]->ref_count || rt_device_open(dev[n], RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_INT_TX))
        {
            break;
        }
        opened++;
        int rc = rt_device_control(dev[n], RT_CAN_CMD_SET_MODE, (void *)(rt_ubase_t)(bus ? RT_CAN_MODE_NORMAL : RT_CAN_MODE_LOOPBACK));
        rt_kprintf("can%d set mode=%d\n", n, rc);
        canstat(n);
        if (rc)
        {
            goto out;
        }
    }
    rt_thread_mdelay(5);
    if (opened != 2)
    {
        goto out;
    }
    canstat(0);
    canstat(1);
    for (int n = 0; n < 2; n++)
    {
        int ok = 0;
        for (int k = 0; k < 4 * rounds; k++)
        {
            int i = k % 4;
            struct rt_can_msg tx = { .id = 0x456, .len = 8, .data = { 1, 2, 3, 4, 5, 6, 7, 8 } }, rx = { .hdr_index = -1 };
            tx.data[0] = k;
            tx.data[1] = k >> 8;
            tx.ide = i & 1;
            tx.rtr = i >> 1;
            if (tx.ide)
            {
                tx.id = high ? 0x1abc1234 : 0x1abc34;
            }
            int sent = rt_device_write(dev[n], 0, &tx, sizeof(tx));
            rt_thread_mdelay(5);
            int got = rt_device_read(dev[bus ? 1 - n : n], 0, &rx, sizeof(rx));
            if (sent != sizeof(tx) || got != sizeof(rx) || rx.id != tx.id || rx.len != tx.len || rx.ide != tx.ide || rx.rtr != tx.rtr || (!tx.rtr && rt_memcmp(tx.data, rx.data, 8)))
            {
                rt_kprintf("can%d frame=%d write=%d read=%d expected=%x got=%x len=%d ide=%d rtr=%d\n", n, i, sent, got, tx.id, rx.id, rx.len, rx.ide, rx.rtr);
                break;
            }
            ok++;
        }
        canstat(n);
        rt_kprintf("can%d %d/%d\n", n, ok, 4 * rounds);
        total += ok;
    }
out:
    while (opened)
    {
        rt_device_t current = dev[--opened];
        rt_device_control(current, RT_CAN_CMD_SET_MODE, (void *)(rt_ubase_t)RT_CAN_MODE_NORMAL);
        rt_device_close(current);
    }
    rt_kprintf("CAN %s %d/%d\n", bus ? "bus" : "self", total, 8 * rounds);
    return total == 8 * rounds ? 0 : -1;
}
MSH_CMD_EXPORT(cantest, Check both CAN controllers);

static void check_result(void)
{
    char *args[] = { "cantest", "high" };
    int rc = cantest(2, args);
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.can.loopback", RT_NULL, RT_NULL, 30);
