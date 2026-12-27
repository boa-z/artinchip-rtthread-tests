/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static volatile int active, ready, done, bad;
static volatile rt_uint32_t counts[2];
static void fpworker(void *arg)
{
    rt_ubase_t n = (rt_ubase_t)arg;
    rt_uint64_t pattern = 0x4008000011234567UL + n;
    rt_ubase_t csr = n ? 0x41 : 0x22;
    rt_ubase_t got, flags;
    rt_uint32_t last = 0;
    rt_tick_t start = rt_tick_get();
    __asm__ volatile("fmv.d.x ft0,%0; fscsr %1" ::"r"(pattern), "r"(csr)
                     : "ft0", "memory");
    while (rt_tick_get() - start < RT_TICK_PER_SECOND / 2)
    {
        __asm__ volatile("fmv.x.d %0,ft0; frcsr %1"
                         : "=r"(got), "=r"(flags)::"memory");
        if (got != pattern || flags != csr)
        {
            bad = 1;
        }
        if (counts[1 - n] != last)
        {
            last = counts[1 - n];
            ready++;
        }
        counts[n]++;
    }
    __asm__ volatile("fscsr zero" ::: "memory");
    rt_base_t level = rt_hw_interrupt_disable();
    done++;
    rt_hw_interrupt_enable(level);
}
int fpcheck(void)
{
    if (active)
    {
        return -1;
    }
    active = 1;
    ready = done = bad = 0;
    counts[0] = counts[1] = 0;
    rt_thread_t a = rt_thread_create("fp0", fpworker, 0, 2048, 15, 2);
    rt_thread_t b = rt_thread_create("fp1", fpworker, (void *)1, 2048, 15, 2);
    if (!a || !b)
    {
        if (a)
        {
            rt_thread_delete(a);
        }
        if (b)
        {
            rt_thread_delete(b);
        }
        active = 0;
        return -1;
    }
    rt_enter_critical();
    rt_thread_startup(a);
    rt_thread_startup(b);
    rt_exit_critical();
    while (done < 2)
    {
        rt_thread_mdelay(10);
    }
    rt_kprintf("FP64 + fcsr %s (%u %u)\n", ready > 10 && !bad ? "PASS" : "FAIL",
               counts[0], counts[1]);
    active = 0;
    return bad || ready <= 10 ? -1 : 0;
}
MSH_CMD_EXPORT(fpcheck, Check preempted floating point state);

static void check_result(void)
{
    int rc = fpcheck();
    uassert_int_equal(rc, RT_EOK);
}

static void testcase(void)
{
    UTEST_UNIT_RUN(check_result);
}
UTEST_TC_EXPORT(testcase, "bsp.d213.fpu.context", RT_NULL, RT_NULL, 30);
