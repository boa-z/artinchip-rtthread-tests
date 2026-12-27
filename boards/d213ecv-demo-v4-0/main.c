/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static void boardstat(void)
{
    rt_kprintf("D213 FRA0=%08x FRA1=%08x FRA2=%08x DISP=%08x DE=%08x LVDS=%08x AUDIO=%08x\n",
               HWREG32(0x18020020), HWREG32(0x18020024), HWREG32(0x18020028), HWREG32(0x18020220),
               HWREG32(0x180208c0), HWREG32(0x18020884), HWREG32(0x18020830));
    rt_kprintf("lcd=%d sound0=%d e0=%d DMA=%08x GMAC=%08x OUT2=%08x\n", !!rt_device_find("lcd"),
               !!rt_device_find("sound0"), !!rt_device_find("e0"), HWREG32(0x18020410), HWREG32(0x18020440), HWREG32(0x180200e8));
    if (rt_device_find("lcd"))
    {
        rt_kprintf("DE timing=%08x sta=%08x frame=%08x LVDS ctrl=%08x phy=%08x\n", HWREG32(0x18a001d0),
                   HWREG32(0x18a001d8), HWREG32(0x18a000cc), HWREG32(0x18810000), HWREG32(0x18810034));
    }
}
MSH_CMD_EXPORT(boardstat, D213 clock and display state);
int main(void)
{
    rt_kprintf("D213ECV-DEMO-V4-0 board R12 native tests LVGL 9.6.1 diagnostic\n");
    boardstat();
    return getest();
}
static int r10check(void)
{
    int errors = 0;
    char *args[] = { "cantest", "high" };
    boardstat();
#define CHECK(call)                           \
    do                                        \
    {                                         \
        int result = (call);                  \
        rt_kprintf(#call " rc=%d\n", result); \
        errors += result != 0;                \
    } while (0)
    CHECK(irqcheck());
    CHECK(cantest(2, args));
    CHECK(fpcheck());
    CHECK(getest());
    CHECK(wdtcheck());
    CHECK(rtccheck());
    CHECK(keyadc());
    CHECK(i2ccheck());
    CHECK(pwmcheck());
    CHECK(nandcheck());
    CHECK(sdcheck(0, RT_NULL));
    CHECK(sdlimits());
#undef CHECK
    rt_kprintf("R8-R10 failures=%d/12\n", errors);
    return errors ? -1 : 0;
}
MSH_CMD_EXPORT(r10check, Combined board tests);
