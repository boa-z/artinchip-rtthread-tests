/* SPDX-License-Identifier: Apache-2.0 */

#include <rtthread.h>
#include <rtdevice.h>
#include <board.h>
#include <csr.h>
#include <stack.h>
#include <riscv_timer.h>

/* Reserve lines 80/81 (D133 UART4/5 or D126 UART2/3) for this diagnostic. */
#define LOW_IRQ 80
#define HIGH_IRQ 81
#define LINE(n, off) HWREG8(AIC_CLIC_BASE + 0x1000 + 4 * (n) + (off))
#define IP(n) LINE(n, 0)
#define IE(n) LINE(n, 1)
#define ATTR(n) LINE(n, 2)
#define CTL(n) LINE(n, 3)
#define MIL() (csr_read(0x346) >> 24)
#define SAMPLES 1000
#define BURST 4096
#define GUARD 0x55aa1234U

static volatile unsigned low, high, depth, resumed, awake, errors;
static volatile unsigned entry_cycle, leave, burst, remaining, nested;
static volatile rt_ubase_t outer_sp, inner_sp;
static struct rt_semaphore wake;
static unsigned latency[SAMPLES], tail[SAMPLES];
static unsigned shv;

#ifdef COUNT_TRAPS
static volatile unsigned traps, largest;
extern void __real_rt_hw_trap(struct rt_hw_stack_frame *regs);

void __wrap_rt_hw_trap(struct rt_hw_stack_frame *regs)
{
    unsigned before = low;

    __real_rt_hw_trap(regs);
    if (burst && low != before)
    {
        unsigned handled = low - before;

        traps++;
        if (handled > largest)
        {
            largest = handled;
        }
    }
}
#endif

rt_inline unsigned cycles(void)
{
    return csr_read(mcycle);
}

static void receiver(void *arg)
{
    if (rt_sem_take(&wake, RT_WAITING_FOREVER) == RT_EOK)
    {
        awake = resumed && !rt_interrupt_get_nest() && !MIL() ? 1 : 2;
    }
}

static void high_isr(int irq, void *arg)
{
    if (!shv)
    {
        IP(HIGH_IRQ) = 0;
    }
    __asm__ volatile("mv %0, sp" : "=r"(inner_sp));
    depth = rt_interrupt_get_nest();
    high++;
    if (rt_sem_release(&wake) != RT_EOK)
    {
        errors++;
    }
}

static void low_isr(int irq, void *arg)
{
    entry_cycle = cycles();
    if (!shv)
    {
        IP(LOW_IRQ) = 0;
    }
    low++;
    if (nested)
    {
        unsigned level = MIL();
        rt_uint64_t start = riscv_timer_rdtime();

        nested = 0;
        __asm__ volatile("mv %0, sp" : "=r"(outer_sp));
        IP(HIGH_IRQ) = 1;
        csr_set(mstatus, SR_MIE);
        while (!high && riscv_timer_rdtime() - start < AIC_CLINT_FREQ / 100)
        {
        }
        csr_clear(mstatus, SR_MIE);
        resumed = high == 1 && MIL() == level && !awake && rt_interrupt_get_nest() == 1;
    }
    if (burst && remaining && --remaining)
    {
        IP(LOW_IRQ) = 1;
    }
    leave = cycles();
}

static int trigger(unsigned count)
{
    unsigned target = low + count;
    rt_uint64_t start = riscv_timer_rdtime();

    IP(LOW_IRQ) = 1;
    while (low != target)
    {
        if (riscv_timer_rdtime() - start > AIC_CLINT_FREQ)
        {
            return -RT_ETIMEOUT;
        }
    }
    return RT_EOK;
}

static void report(const char *label, unsigned *data)
{
    rt_uint64_t sum = 0;

    for (unsigned i = 0; i < SAMPLES; ++i)
    {
        unsigned sample = data[i];
        unsigned j = i;

        sum += sample;
        while (j && sample < data[j - 1])
        {
            data[j] = data[j - 1];
            --j;
        }
        data[j] = sample;
    }
    rt_kprintf("%s n=%u min=%u mean=%u p99=%u max=%u cycles\n", label, SAMPLES, data[0],
               (unsigned)(sum / SAMPLES), data[SAMPLES * 99 / 100 - 1], data[SAMPLES - 1]);
}

static int measure(void)
{
    unsigned start, stop, ticks, instructions;
    int rc;

    start = cycles();
    stop = cycles();
    rt_kprintf("mcycle probe=%u\n", stop - start);
    for (unsigned i = 0; i < SAMPLES; ++i)
    {
        unsigned before = low;
        rt_uint64_t limit = riscv_timer_rdtime();

        start = cycles();
        IP(LOW_IRQ) = 1;
        while (low == before)
        {
            if (riscv_timer_rdtime() - limit > AIC_CLINT_FREQ / 10)
            {
                return -RT_ETIMEOUT;
            }
        }
        stop = cycles();
        latency[i] = entry_cycle - start;
        tail[i] = stop - leave;
        if (low != before + 1 || stop == start)
        {
            return -RT_ERROR;
        }
    }
    report("pend-to-handler", latency);
    report("handler-to-observer", tail);
    remaining = BURST;
#ifdef COUNT_TRAPS
    traps = largest = 0;
#endif
    burst = 1;
    ticks = riscv_timer_rdtime();
    instructions = csr_read(minstret);
    start = cycles();
    rc = trigger(BURST);
    stop = cycles();
    instructions = csr_read(minstret) - instructions;
    ticks = (unsigned)riscv_timer_rdtime() - ticks;
    burst = 0;
#ifdef COUNT_TRAPS
    rt_kprintf("burst traps=%u largest=%u\n", traps, largest);
#ifdef RISCV_CLIC_MNXTI_BUDGET
    if (!traps || largest > RISCV_CLIC_MNXTI_BUDGET || largest < 2)
#else
    if (traps != BURST || largest != 1)
#endif
    {
        return -RT_ERROR;
    }
#endif
    if (rc || remaining || !ticks)
    {
        return -RT_ERROR;
    }
    rt_kprintf("burst=%u cycles=%u instret=%u mtime=%u irq/s=%u\n", BURST, stop - start, instructions,
               ticks, (unsigned)((rt_uint64_t)BURST * AIC_CLINT_FREQ / ticks));
    return RT_EOK;
}

static int clicbench(void)
{
    rt_ubase_t top = (rt_ubase_t)riscv_irq_stack_top();
    volatile unsigned *guard = (volatile unsigned *)(top - ARCH_RISCV_IRQ_STACK_SIZE);
    unsigned attr[2], ctl[2];
    int rc;

    if (IE(LOW_IRQ) || IE(HIGH_IRQ) || IP(LOW_IRQ) || IP(HIGH_IRQ) || MIL() ||
        csr_read(mscratch) != top || (csr_read(mtvec) & 3) != 3)
    {
        return -RT_EBUSY;
    }
    low = high = resumed = awake = errors = depth = 0;
    nested = 1;
    *guard = GUARD;
    shv = ATTR(LOW_IRQ) & 1;
    rt_kprintf("CLIC %s shv=%u mtvt=%08x mex=%08x\n", PROFILE, shv, csr_read(0x307), csr_read(0x7e1));
    if (shv != EXPECT_SHV || shv != (ATTR(HIGH_IRQ) & 1))
    {
        return -RT_ERROR;
    }
    rc = rt_sem_init(&wake, "irqwake", 0, RT_IPC_FLAG_FIFO);
    if (rc)
    {
        return rc;
    }
    rt_thread_t thread = rt_thread_create("irqwake", receiver, RT_NULL, 2048, 8, 1);
    if (!thread || rt_thread_startup(thread) != RT_EOK)
    {
        if (thread)
        {
            rt_thread_delete(thread);
        }
        rt_sem_detach(&wake);
        return -RT_ERROR;
    }
    rt_hw_interrupt_install(LOW_IRQ, low_isr, RT_NULL, "low");
    rt_hw_interrupt_install(HIGH_IRQ, high_isr, RT_NULL, "high");
    for (int i = 0; i < 2; ++i)
    {
        int irq = LOW_IRQ + i;
        attr[i] = ATTR(irq);
        ctl[i] = CTL(irq);
        ATTR(irq) = (attr[i] & ~6U) | 2U;
        CTL(irq) = i ? 0xc0 : 0x40;
        IP(irq) = 0;
        rt_hw_interrupt_umask(irq);
    }
    rc = trigger(1);
    if (!rc && !MIL())
    {
        rc = trigger(1);
    }
    rt_tick_t ticks = rt_tick_get();
    rt_uint64_t start = riscv_timer_rdtime();
    while (riscv_timer_rdtime() - start < AIC_CLINT_FREQ / 20)
    {
    }
    ticks = rt_tick_get() - ticks;
    rt_kprintf("low=%u high=%u depth=%u resumed=%u awake=%u MIL=%u ticks=%u stack=%u/%u\n", low, high,
               depth, resumed, awake, MIL(), ticks, top - outer_sp, top - inner_sp);
    if (low != 2 || high != 1 || depth != 2 || !resumed || awake != 1 || MIL() || !ticks ||
        outer_sp >= top || inner_sp >= outer_sp || inner_sp <= (rt_ubase_t)guard ||
        ((outer_sp | inner_sp) & 15) || errors)
    {
        rc = -RT_ERROR;
    }
    if (!rc)
    {
        rc = measure();
    }
    for (int i = 0; i < 2; ++i)
    {
        int irq = LOW_IRQ + i;
        rt_hw_interrupt_mask(irq);
        IP(irq) = 0;
        CTL(irq) = ctl[i];
        ATTR(irq) = attr[i];
    }
    rt_sem_detach(&wake);
    if (*guard != GUARD || csr_read(mscratch) != top || MIL() || low != 2 + SAMPLES + BURST)
    {
        rc = -RT_ERROR;
    }
    rt_kprintf("clicbench rc=%d hits=%u guard=%08x\n", rc, low, *guard);
    return rc;
}
MSH_CMD_EXPORT(clicbench, Test CLIC preemption and interrupt throughput);

int main(void)
{
    rt_kprintf("E907 %s - run clicbench and fpall\n", PROFILE);
    return 0;
}

/* The preemption window contains no calls. Across a voluntary yield
 * only the callee-saved floating point registers are ABI-preserved. */
#if __riscv_flen == 64
typedef rt_uint64_t fp_bits_t;
#define LOAD_FP "fld "
#define STORE_FP "fsd "
#define FP_STEP "8"
#else
typedef rt_uint32_t fp_bits_t;
#define LOAD_FP "flw "
#define STORE_FP "fsw "
#define FP_STEP "4"
#endif

static unsigned snapshot(const fp_bits_t *in, fp_bits_t *out, unsigned flags, int yield)
{
    unsigned got;
    __asm__ volatile(
        ".irp "
        "reg,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
        LOAD_FP "f\\reg," FP_STEP "*\\reg(%1)\n.endr\n"
        "fscsr %3\n"
        "beqz %4,1f\ncall rt_thread_yield\nj 3f\n"
        "1: li t4,0x12345678\nli t5,0x13579bdf\nli t6,0x2468ace0\n"
        "li a6,0x456789ab\nli a7,0x76543210\n"
        "li t0,0x2000bff8\nlw t1,0(t0)\nli t3,24000\n"
        "2: lw t2,0(t0)\nsub t2,t2,t1\nbltu t2,t3,2b\n"
        "li t1,0x12345678\nbne t1,t4,4f\n"
        "li t1,0x13579bdf\nbne t1,t5,4f\n"
        "li t1,0x2468ace0\nbne t1,t6,4f\n"
        "li t1,0x456789ab\nbne t1,a6,4f\n"
        "li t1,0x76543210\nbne t1,a7,4f\n"
        "3: frcsr %0\nj 5f\n4: li %0,-1\n5:\n"
        ".irp "
        "reg,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
        STORE_FP "f\\reg," FP_STEP "*\\reg(%2)\n.endr\nfscsr zero\n"
        : "=&r"(got)
        : "r"(in), "r"(out), "r"(flags), "r"(yield)
        : "memory", "ra", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "t0", "t1", "t2", "t3", "t4",
          "t5", "t6", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12",
          "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25",
          "f26", "f27", "f28", "f29", "f30", "f31");
    return got;
}
struct result
{
    volatile unsigned rounds, errors, overlaps;
};
static struct result test[2][2];
static volatile int done;
static void worker(void *arg)
{
    unsigned n = (unsigned)arg;
    fp_bits_t in[32], out[32];
    for (int y = 0; y < 2; y++)
    {
        struct result *r = &test[y][n];
        for (int round = 0; round < 64; round++)
        {
            unsigned flags = n ? 0x41 : 0x22;
            for (unsigned i = 0; i < 32; i++)
                in[i] = (fp_bits_t)0x4008000011230000ULL + (n << 20) + (round << 8) + i;
            unsigned other = test[y][1 - n].rounds;
            if (snapshot(in, out, flags, y) != flags)
                r->errors++;
            for (unsigned i = 0; i < 32; i++)
            {
                if (y && i != 8 && i != 9 && (i < 18 || i > 27))
                    continue;
                if (in[i] != out[i])
                    r->errors++;
            }
            r->rounds++;
            if (other != test[y][1 - n].rounds)
                r->overlaps++;
        }
        if (!y)
            while (test[0][1 - n].rounds < 64)
                rt_thread_yield();
    }
    rt_base_t level = rt_hw_interrupt_disable();
    done++;
    rt_hw_interrupt_enable(level);
}
static int fpall(void)
{
    rt_thread_t a = rt_thread_create("fpa", worker, 0, 4096, 15, 2);
    rt_thread_t b = rt_thread_create("fpb", worker, (void *)1, 4096, 15, 2);
    if (!a || !b)
    {
        if (a)
            rt_thread_delete(a);
        if (b)
            rt_thread_delete(b);
        return -RT_ENOMEM;
    }
    done = 0;
    rt_memset(test, 0, sizeof(test));
    rt_enter_critical();
    rt_thread_startup(a);
    rt_thread_startup(b);
    rt_exit_critical();
    while (done < 2)
        rt_thread_mdelay(5);
    int err = 0;
    for (int y = 0; y < 2; y++)
    {
        struct result *r = test[y];
        unsigned count = r[0].overlaps + r[1].overlaps;
        unsigned errors = r[0].errors + r[1].errors;
        rt_kprintf("%s rounds=%u overlaps=%u errors=%u\n",
                   y ? "yield fs0-fs11 + fcsr" : "preempt GPR + f0-f31 + fcsr",
                   r[0].rounds + r[1].rounds, count, errors);
        if (count < 20 || errors)
            err = -RT_ERROR;
    }
    return err;
}
MSH_CMD_EXPORT(fpall, test all FP registers);
