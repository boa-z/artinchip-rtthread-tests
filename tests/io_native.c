/* SPDX-License-Identifier: Apache-2.0 */

#include <rtdevice.h>
#include <interrupt.h>
#include <cache.h>

#include <drivers/clock_time.h>
#include <drivers/mtd_nand.h>
#include <drivers/dev_audio.h>
#include "board.h"
#include "aic_ge.h"
#include "aic_dma_copy.h"
#include "aic_cmu_reg.h"
#include "aic_gpio_reg.h"

#ifdef AIC_SOC_D13X
#define RAM_PORT 0U
#else
#define RAM_PORT 1U
#endif
#define DMA_PACKAGES(n) aic_read32(0x10000130UL + (n) * 0x40U)
#define DMA_CONFIG(n) aic_read32(0x1000010cUL + (n) * 0x40U)

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("IO FAIL %d %s\n", __LINE__, #expr); return -1; } } while (0)

rt_align(64) static rt_uint16_t source[64], target[64];
static rt_uint8_t data[4098];

static int playback(struct rt_mtd_nand_device *nand, int rate)
{
    static rt_int16_t pcm[2048];
    rt_device_t dev = rt_device_find("sound0");
    struct rt_audio_caps caps = { AUDIO_TYPE_OUTPUT, AUDIO_DSP_PARAM, .udata.config = { rate, 2, 16 } };
    int stream = AUDIO_STREAM_REPLAY;
    rt_base_t pa = rt_pin_get(BSP_AUDIO_PA_PIN);
    rt_uint32_t before = aic_read32(0x1861004cUL);

    CHECK(dev && pa >= 0 && !rt_device_open(dev, RT_DEVICE_OFLAG_WRONLY));
    rt_ubase_t output = AIC_GPIO_BASE + (pa / 32) * AIC_GPIO_GROUP_STRIDE + 4;
    rt_uint32_t mask = 1U << (pa % 32);
    CHECK(aic_read32(output) & mask);
    caps.udata.config.samplerate = 44100;
    CHECK(rt_device_control(dev, AUDIO_CTL_CONFIGURE, &caps) != RT_EOK);
    caps.udata.config.samplerate = rate;
    CHECK(!rt_device_control(dev, AUDIO_CTL_CONFIGURE, &caps));
    for (int i = 0; i < 2048; i++)
    {
        pcm[i] = (i % 64 - 32) * 100;
    }
    for (int i = 0; i < 5; i++)
    {
        CHECK(rt_device_write(dev, 0, pcm, sizeof(pcm)) == sizeof(pcm));
        if (i == 2)
        {
            CHECK(!(aic_read32(output) & mask));
            CHECK(!rt_mtd_nand_read(nand, 1, data + 1, 2048, RT_NULL, 0));
        }
    }
    CHECK(!rt_device_control(dev, AUDIO_CTL_STOP, &stream));
    CHECK(!rt_device_close(dev));
    CHECK(aic_read32(output) & mask);
    rt_uint32_t count = aic_read32(0x1861004cUL);
    rt_kprintf("Audio %d Hz count %u -> %u\n", rate, before, count);
    CHECK(count - before == 5 * 1024);
    return 0;
}

static int check_cmu(void)
{
    const rt_uint32_t enabled = AIC_CMU_BUS_GATE | AIC_CMU_MODULE_GATE | AIC_CMU_RESET_N;
    const rt_uint32_t mask = enabled | AIC_CMU_MODULE_DIV_MASK;
    rt_uint32_t spi = aic_read32(AIC_CMU_BASE + AIC_CMU_QSPI_REG(0));
    rt_uint32_t sd = aic_read32(AIC_CMU_BASE + AIC_CMU_SDMC1_REG);
    rt_uint32_t ge = aic_read32(AIC_CMU_BASE + AIC_CMU_GE_REG);

#ifdef RT_USING_ADC_V2
    CHECK((spi & mask) == (enabled | 24U));
    CHECK((sd & mask) == (enabled | 12U));
    CHECK((ge & mask) == (enabled | 5U));
    CHECK(aic_read32(AIC_CMU_BASE + AIC_CMU_PLL_FRA0_CFG) == 0x100001U);
#else
    CHECK((spi & mask) == enabled && (sd & mask) == enabled && (ge & mask) == enabled);
#endif
    CHECK(!aic_storage_clock_enable(AIC_CMU_QSPI_REG(0), 0));
    CHECK(!aic_storage_clock_enable(AIC_CMU_SDMC1_REG, 1));
    CHECK(!aic_storage_clock_enable(AIC_CMU_GE_REG, 50000000));
    CHECK(aic_read32(AIC_CMU_BASE + AIC_CMU_QSPI_REG(0)) == spi);
    CHECK(aic_read32(AIC_CMU_BASE + AIC_CMU_SDMC1_REG) == sd);
    CHECK(aic_read32(AIC_CMU_BASE + AIC_CMU_GE_REG) == ge);
    rt_kprintf("CMU dividers PASS\n");
    return 0;
}

static int check_cache(void)
{
    rt_align(64) static rt_uint8_t buffer[192];

    /* Exercise unaligned endpoints and a range spanning several lines.
     * Write back the entire buffer before discarding any partial line. */
    rt_memset(buffer, 0xa5, sizeof(buffer));
    rt_hw_cpu_dcache_ops(RT_HW_CACHE_FLUSH, buffer, sizeof(buffer));
    rt_hw_cpu_dcache_ops(RT_HW_CACHE_INVALIDATE, buffer + 31, 100);
    rt_hw_cpu_dcache_clean_and_invalidate(buffer + 63, 2);
    rt_hw_cpu_dcache_ops(RT_HW_CACHE_FLUSH, buffer, 0);
    for (rt_size_t i = 0; i < sizeof(buffer); i++)
    {
        CHECK(buffer[i] == 0xa5);
    }
    rt_kprintf("RT-Thread cache hooks PASS\n");
    return 0;
}

static int check_dma(void)
{
    rt_align(64) static rt_uint8_t src[5][1024];
    rt_align(64) static rt_uint8_t dst[5][1152];
    rt_uint32_t tickets[5], extra;
    CHECK(aic_dma_copy_start(dst, src, 0, &extra) == -RT_EINVAL);
    CHECK(aic_dma_copy_start(dst[0] + 1, src, 64, &extra) == -RT_EINVAL);
    CHECK(aic_dma_copy_start(src[0] + 64, src, 128, &extra) == -RT_EINVAL);
    CHECK(aic_dma_copy_start(dst, src, 65, &extra) == -RT_EINVAL);
    CHECK(aic_dma_copy_start(dst, (void *)0x10000000UL, 64, &extra) == -RT_EINVAL);
    for (int i = 0; i < 5; i++)
    {
        for (int j = 0; j < sizeof(src[i]); j++)
        {
            src[i][j] = i * 11 + j;
        }
        rt_memset(dst[i], 0xa5, sizeof(dst[i]));
        CHECK(!aic_dma_copy_start(dst[i] + 64, src[i], sizeof(src[i]), &tickets[i]));
    }
    CHECK(aic_dma_copy_start(dst, src, 64, &extra) == -RT_EBUSY);
    for (int i = 4; i >= 0; i--)
    {
        CHECK(!aic_dma_copy_finish(tickets[i], RT_TICK_PER_SECOND));
        CHECK((DMA_CONFIG(i + 3) & 0x001f001fU) == ((RAM_PORT << 16) | RAM_PORT));
        CHECK(!rt_memcmp(src[i], dst[i] + 64, sizeof(src[i])));
        for (int j = 0; j < 64; j++)
        {
            CHECK(dst[i][j] == 0xa5 && dst[i][1088 + j] == 0xa5);
        }
    }
    CHECK(aic_dma_copy_start(dst, src, 64, (rt_uint32_t *)dst) == -RT_EINVAL);
    /* Withhold the completion IRQ without changing the DMA model. */
    rt_hw_interrupt_mask(AIC_IRQ_VECTOR(32));
    CHECK(!aic_dma_copy_start(dst, src, 64, &extra));
    CHECK(aic_dma_copy_finish(tickets[0], 0) == -RT_EINVAL);
    rt_err_t ret = aic_dma_copy_finish(extra, 0);
    rt_hw_interrupt_umask(AIC_IRQ_VECTOR(32));
    CHECK(ret == -RT_ETIMEOUT);
    CHECK(!aic_dma_copy_start(dst, src, 64, &extra));
    CHECK(!aic_dma_copy_finish(extra, RT_TICK_PER_SECOND));
    CHECK(!rt_memcmp(dst, src, 64));
    struct aic_dma_copy_segment segments[AIC_DMA_COPY_MAX_SEGMENTS];
    rt_uint32_t before = DMA_PACKAGES(3);
    rt_uint32_t ticket = 0x12345678;
    rt_memset(dst, 0xa5, sizeof(dst));
    for (int i = 0; i < AIC_DMA_COPY_MAX_SEGMENTS; i++)
    {
        segments[i].src = src[4 - i % 5];
        segments[i].dst = dst[i % 5] + 64 + (i / 5) * 512;
        segments[i].size = (1 + i % 4) * 64;
    }
    CHECK(aic_dma_copyv_start(RT_NULL, 1, &ticket) == -RT_EINVAL);
    CHECK(aic_dma_copyv_start(segments, 0, &ticket) == -RT_EINVAL);
    CHECK(aic_dma_copyv_start(segments, AIC_DMA_COPY_MAX_SEGMENTS + 1, &ticket) == -RT_EINVAL);
    CHECK(aic_dma_copyv_start(segments, 2, (rt_uint32_t *)segments[1].dst) == -RT_EINVAL);
    struct aic_dma_copy_segment *last = &segments[AIC_DMA_COPY_MAX_SEGMENTS - 1];
    struct aic_dma_copy_segment saved = *last;
    last->dst = (rt_uint8_t *)segments[1].dst + 64;
    CHECK(aic_dma_copyv_start(segments, AIC_DMA_COPY_MAX_SEGMENTS, &ticket) == -RT_EINVAL);
    last->dst = src[4];
    CHECK(aic_dma_copyv_start(segments, AIC_DMA_COPY_MAX_SEGMENTS, &ticket) == -RT_EINVAL);
    *last = saved;
    last->src = segments[0].dst;
    CHECK(aic_dma_copyv_start(segments, AIC_DMA_COPY_MAX_SEGMENTS, &ticket) == -RT_EINVAL);
    *last = saved;
    last->size--;
    CHECK(aic_dma_copyv_start(segments, AIC_DMA_COPY_MAX_SEGMENTS, &ticket) == -RT_EINVAL);
    *last = saved;
    CHECK(ticket == 0x12345678 && DMA_PACKAGES(3) == before && dst[0][64] == 0xa5);

    rt_hw_interrupt_mask(AIC_IRQ_VECTOR(32));
    CHECK(!aic_dma_copyv_start(segments, 2, &ticket));
    CHECK(aic_dma_copy_finish(ticket, 0) == -RT_ETIMEOUT);
    rt_hw_interrupt_umask(AIC_IRQ_VECTOR(32));
    CHECK(aic_dma_copy_finish(ticket, 0) == -RT_EINVAL);
    before = DMA_PACKAGES(3);
    CHECK(!aic_dma_copyv_start(segments, AIC_DMA_COPY_MAX_SEGMENTS, &ticket));
    /* CH3 must signal end of chain and address error, never each task. */
    CHECK((aic_read32(0x10000000UL) & 0xf000U) == 0xc000U);
    rt_memset(segments, 0, sizeof(segments));
    CHECK(!aic_dma_copy_finish(ticket, RT_TICK_PER_SECOND));
    CHECK(DMA_PACKAGES(3) - before == AIC_DMA_COPY_MAX_SEGMENTS);
    for (int i = 0; i < AIC_DMA_COPY_MAX_SEGMENTS; i++)
    {
        rt_uint8_t *out = dst[i % 5] + 64 + (i / 5) * 512;
        int len = (1 + i % 4) * 64;
        CHECK(!rt_memcmp(out, src[4 - i % 5], len));
        CHECK(out[-1] == 0xa5 && out[len] == 0xa5);
    }
    rt_kprintf("GPDMA chain PASS\n");
    rt_kprintf("GPDMA PASS\n");
    return 0;
}

static volatile unsigned int periods;
static volatile unsigned int events;

static rt_err_t timer_fired(rt_device_t dev, rt_size_t size)
{
    periods++;
    return RT_EOK;
}

static void event_fired(void *arg)
{
    events++;
}

static int check_timers(void)
{
    struct rt_clock_hrtimer event;
    rt_device_t dev = rt_device_find("timer2");
    rt_clock_timerval_t delay = { 0, 5000 };
    rt_clock_timerval_t elapsed;
    rt_clock_timer_mode_t mode = CLOCK_TIMER_MODE_PERIOD;
    rt_int32_t hz = 333333;
    unsigned int stopped;

    CHECK(dev && !rt_device_open(dev, RT_DEVICE_OFLAG_RDWR));
#ifdef RT_USING_ADC_V2
    CHECK(aic_pwm_clock_rate() == 100000000U);
#else
    CHECK(aic_pwm_clock_rate() == 24000000U);
#endif
    CHECK(rt_clock_time_get_event_freq() == 1000000);
    CHECK(!rt_device_set_rx_indicate(dev, timer_fired));
    CHECK(rt_device_control(dev, CLOCK_TIMER_CTRL_FREQ_SET, &hz) == -RT_EINVAL);
    hz = 500000;
    CHECK(!rt_device_control(dev, CLOCK_TIMER_CTRL_FREQ_SET, &hz));
    CHECK(rt_device_write(dev, 0, &delay, sizeof(delay)) == sizeof(delay));
    rt_thread_mdelay(25);
    CHECK(periods == 1);
    CHECK(!rt_device_control(dev, CLOCK_TIMER_CTRL_MODE_SET, &mode));
    CHECK(rt_device_write(dev, 0, &delay, sizeof(delay)) == sizeof(delay));
    CHECK(rt_device_control(dev, CLOCK_TIMER_CTRL_FREQ_SET, &hz) == -RT_EBUSY);
    rt_clock_hrtimer_init(&event, "long", RT_TIMER_FLAG_ONE_SHOT, event_fired, RT_NULL);
    CHECK(!rt_clock_hrtimer_start(&event, rt_clock_time_get_freq() / 10));
    rt_thread_mdelay(35);
    CHECK(periods >= 3 && events == 0);
    CHECK(rt_device_read(dev, 0, &elapsed, sizeof(elapsed)) == sizeof(elapsed));
    CHECK(elapsed.sec || elapsed.usec > 5000);
    CHECK(!rt_device_control(dev, CLOCK_TIMER_CTRL_STOP, RT_NULL));
    stopped = periods;
    rt_thread_mdelay(100);
    CHECK(periods == stopped && events == 1);
    CHECK(!rt_clock_hrtimer_detach(&event));
    CHECK(!rt_device_close(dev));
    CHECK(!rt_device_open(dev, RT_DEVICE_OFLAG_RDWR));
    CHECK(!rt_device_close(dev));
    rt_kprintf("Clock timer PASS\n");
    return 0;
}

int main(void)
{
    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find(BSP_GT911_BUS);
    rt_uint8_t id[4] = {0};
    rt_device_t touch = rt_device_find("touch");
    struct rt_device_pwm *pwm = (void *)rt_device_find("pwm0");
    struct rt_mtd_nand_device *nand = (void *)rt_device_find("nand0");
    rt_device_t sd = RT_NULL;

    CHECK(!check_cmu());
    CHECK(!check_cache());
    CHECK(!check_dma());
    CHECK(bus && touch && rt_i2c_bus_device_find("i2c0"));
    CHECK(rt_i2c_master_recv(bus, 0x61, 0, id, 1) != 1);
    CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_GET_ID, id));
    CHECK(!rt_memcmp(id, "911", 3));
    rt_uint8_t address[] = { 0x81, 0x40 };
    struct rt_i2c_msg msgs[] = {
        { 0x5d, RT_I2C_WR, 2, address },
        { 0x5d, RT_I2C_RD, 3, id },
    };
    rt_uint32_t bus_rates[] = { 400000, 333333, 1000000, 199, 100000 };
    CHECK(bus->config.usage_freq == 100000);
    for (int i = 0; i < sizeof(bus_rates) / sizeof(bus_rates[0]); i++)
    {
        CHECK(!rt_i2c_control(bus, RT_I2C_CTRL_SET_MAX_HZ, &bus_rates[i]));
        rt_memset(id, 0, sizeof(id));
        if (bus_rates[i] == 199)
        {
            CHECK(rt_i2c_transfer(bus, msgs, 2) == -RT_EINVAL);
            continue;
        }
        CHECK(rt_i2c_transfer(bus, msgs, 2) == 2 && !rt_memcmp(id, "911", 3));
        CHECK(bus->config.usage_freq == (bus_rates[i] == 333333 ? 24000000 / 73 :
                                         bus_rates[i] == 100000 ? 100000 : 400000));
    }
    CHECK(rt_i2c_bus_device_find("i2c0")->config.usage_freq == 100000);
    msgs[1].flags |= RT_I2C_NO_START;
    CHECK(rt_i2c_transfer(bus, msgs, 2) == -RT_EINVAL);
    msgs[1].flags = RT_I2C_RD;
    CHECK(rt_i2c_transfer(bus, msgs, 2) == 2);
    rt_kprintf("GT911 after NACK PASS\n");

#ifdef RT_USING_ADC_V2
    rt_adc_device_t adc = (rt_adc_device_t)rt_device_find("adc0");
    rt_adc_device_t tsen = (rt_adc_device_t)rt_device_find("tsen");
    rt_uint32_t samples[2];
    struct rt_adc_sequence_cfg cfg = { .buffer = samples, .buffer_length = 2, .timeout_ms = 50 };
    rt_size_t count;
    rt_uint8_t bits;

    CHECK(adc && tsen);
    CHECK(!rt_device_open(&adc->parent, RT_DEVICE_OFLAG_RDONLY));
    CHECK(!rt_device_open(&tsen->parent, RT_DEVICE_OFLAG_RDONLY));
    CHECK(!rt_device_control(&adc->parent, RT_ADC_CMD_GET_RESOLUTION, &bits) && bits == 12);
    CHECK(rt_adc_read_sequence(adc, 1, &cfg, &count) == -RT_EINVAL && !count);
    CHECK(rt_adc_read_sequence(tsen, 5, &cfg, &count) == -RT_EINVAL && !count);
    cfg.buffer_length = 1;
    CHECK(rt_adc_read_sequence(tsen, 3, &cfg, &count) == -RT_EINVAL && !count);
    for (int i = 0; i < 16; i++)
    {
        CHECK(!rt_adc_read_sequence(adc, RT_ADC_CHANNEL_MASK(BSP_GPAI_CHANNEL), &cfg, &count));
        CHECK(count == 1 && samples[0] == 2048);
    }
    cfg.buffer_length = 2;
    CHECK(!rt_adc_read_sequence(tsen, 3, &cfg, &count));
    CHECK(count == 2 && samples[0] == 1930 && samples[1] == 1932);
    CHECK(!rt_adc_read_sequence(tsen, 2, &cfg, &count));
    CHECK(count == 1 && samples[0] == 1932);
    CHECK(!rt_device_close(&tsen->parent) && !rt_device_close(&adc->parent));
    rt_kprintf("ADC v2 GPAI TSEN PASS\n");
#else
#ifdef BSP_USING_I2C1
    CHECK(rt_i2c_bus_device_find("i2c1") && !rt_device_find("adc0"));
    for (int i = 3; i <= 7; i++)
    {
        char name[] = "uart0";
        name[4] += i;
        CHECK(rt_device_find(name));
    }
    rt_kprintf("I2C1 UART3-7 PASS\n");
#else
    rt_adc_device_t adc = (rt_adc_device_t)rt_device_find("adc0");
    CHECK(adc && !rt_adc_enable(adc, BSP_GPAI_CHANNEL));
    for (int i = 0; i < 16; i++)
    {
        rt_uint32_t raw;
        CHECK(!adc->ops->convert(adc, BSP_GPAI_CHANNEL, &raw));
        CHECK(raw == 2048);
    }
    CHECK(!rt_adc_disable(adc, BSP_GPAI_CHANNEL));
    rt_kprintf("ADC PASS\n");
#endif
    rt_adc_device_t tsen = (rt_adc_device_t)rt_device_find("tsen");
    rt_uint32_t sample;
    CHECK(tsen && rt_adc_enable(tsen, 2) == -RT_EINVAL);
    CHECK(tsen->ops->convert(tsen, 0, &sample) == -RT_EBUSY);
    CHECK(!rt_adc_enable(tsen, 0) && !rt_adc_enable(tsen, 1));
    CHECK(rt_adc_read(tsen, 0) == 1930 && rt_adc_read(tsen, 1) == 1932);
    CHECK(!rt_adc_disable(tsen, 0) && rt_adc_read(tsen, 1) == 1932);
    CHECK(!rt_adc_disable(tsen, 1));
    rt_kprintf("TSEN PASS\n");
#endif
    CHECK(pwm && !rt_pwm_set(pwm, BSP_PWM_CHANNEL, 50000, 12000));
    CHECK(!rt_pwm_enable(pwm, BSP_PWM_CHANNEL));
    CHECK(rt_pwm_set(pwm, BSP_PWM_CHANNEL, 100, 101) != RT_EOK);
    struct rt_pwm_configuration pwm_cfg = { .channel = BSP_PWM_CHANNEL };
    CHECK(!rt_device_control(&pwm->parent, PWM_CMD_GET, &pwm_cfg));
    CHECK(pwm_cfg.period == 50000 && pwm_cfg.pulse == 12000);
    CHECK(!check_timers());
    CHECK(aic_read32(0x19240004UL) & (1U << BSP_PWM_CHANNEL));
    CHECK(!rt_pwm_disable(pwm, BSP_PWM_CHANNEL));
    rt_kprintf("PWM PASS\n");

#ifdef BSP_USING_CAN0
    rt_device_t can = rt_device_find("can0");
    CHECK(can && !rt_device_open(can, RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_INT_TX));
    CHECK(!rt_device_control(can, RT_CAN_CMD_SET_MODE, (void *)(rt_ubase_t)RT_CAN_MODE_LOOPBACK));
    for (int i = 0; i < 4; i++)
    {
        struct rt_can_msg tx = { .id = 0x456, .len = 8, .data = {1,2,3,4,5,6,7,8} };
        struct rt_can_msg rx = { .hdr_index = -1 };

        tx.ide = i & 1;
        tx.rtr = i >> 1;
        if (tx.ide)
            tx.id = 0x1abc1234;
        CHECK(rt_device_write(can, 0, &tx, sizeof(tx)) == sizeof(tx));
        rt_thread_mdelay(5);
        CHECK(rt_device_read(can, 0, &rx, sizeof(rx)) == sizeof(rx));
        CHECK(rx.id == tx.id && rx.ide == tx.ide && rx.rtr == tx.rtr && rx.len == tx.len);
        CHECK(tx.rtr || !rt_memcmp(tx.data, rx.data, 8));
    }
    CHECK(!rt_device_close(can));
    rt_kprintf("CAN PASS\n");

#endif
#ifdef RT_USING_DM
    struct rt_ofw_node *spi0 = rt_ofw_get_alias_node("spi", 0);
    CHECK(spi0 && spi0->dev && spi0->dev == rt_device_find("spi0"));
#ifdef BSP_USING_SPI1
    struct rt_ofw_node *spi1 = rt_ofw_get_alias_node("spi", 1);
    CHECK(spi1 && spi1 != spi0 && spi1->dev && spi1->dev == rt_device_find("spi1"));
#endif
    rt_kprintf("SPI OFW PASS\n");
#endif
    CHECK(nand && rt_mtd_nand_read_id(nand) == 0xefaa21);
    /* READ ID with extra dummy clocks exercises transmit DMA without WREN. */
    struct rt_spi_device *flash = (void *)rt_device_find("spi00");
    data[0] = 0x9f;
    CHECK(flash && rt_spi_send(flash, data, 256) == 256);
#ifdef BSP_SPI_TX_DMA
    CHECK((DMA_CONFIG(0) & 31U) == RAM_PORT);
#endif
    CHECK(!rt_mtd_nand_read(nand, 0, data + 1, 2048, RT_NULL, 0));
    for (int i = 1; i <= 2048; i++)
        CHECK(data[i] == 0xff);
#ifdef BSP_SPI_RX_DMA
    CHECK(((DMA_CONFIG(0) >> 16) & 31U) == RAM_PORT);
#endif
    rt_kprintf("NAND PASS\n");
    for (int i = 0; !sd && i < 100; i++)
    {
        rt_thread_mdelay(10);
        sd = rt_device_find("sd0");
    }
    CHECK(sd && !rt_device_open(sd, RT_DEVICE_OFLAG_RDONLY));
    data[0] = 0xa5;
    data[4097] = 0x5a;
    CHECK(rt_device_read(sd, 8, data + 1, 8) == 8);
    CHECK(data[0] == 0xa5 && data[4097] == 0x5a);
    for (int i = 0; i < 4096; i++)
        CHECK(data[i + 1] == (rt_uint8_t)i);
    CHECK(!rt_device_close(sd));
    rt_kprintf("SD PASS\n");

    CHECK(!aic_ge_rgb565(source, RT_NULL, 32, 32, 2, 0xff00ff00));
    CHECK(!aic_ge_rgb565(target, source, 32, 32, 2, 0));
    CHECK(aic_ge_rgb565(target, source, 0x80000020U, 32, 2, 0) == -RT_EINVAL);
    for (int i = 0; i < 64; i++)
        CHECK(target[i] == 0x07e0);
    rt_kprintf("GE PASS\n");
    static const int rates[] = {48000, 32000, 24000, 16000, 12000, 8000};
    for (rt_size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
    {
        CHECK(!playback(nand, rates[i]));
    }
    CHECK((DMA_CONFIG(2) & 31U) == RAM_PORT);
    rt_kprintf("Audio PASS\nIO PASS\n");
    return 0;
}
