/* SPDX-License-Identifier: Apache-2.0 */

#include <rtdevice.h>
#include <drivers/mtd_nand.h>
#include <drivers/dev_audio.h>
#include "board.h"
#include "aic_ge.h"
#include "aic_gpio_reg.h"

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

int main(void)
{
    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find(BSP_GT911_BUS);
    rt_uint8_t id[4] = {0};
    rt_device_t touch = rt_device_find("touch");
    struct rt_device_pwm *pwm = (void *)rt_device_find("pwm0");
    struct rt_mtd_nand_device *nand = (void *)rt_device_find("nand0");
    rt_device_t sd = RT_NULL;

    CHECK(bus && touch && rt_i2c_bus_device_find("i2c0"));
    CHECK(rt_i2c_master_recv(bus, 0x61, 0, id, 1) != 1);
    CHECK(!rt_device_control(touch, RT_TOUCH_CTRL_GET_ID, id));
    CHECK(!rt_memcmp(id, "911", 3));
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
    CHECK(nand && rt_mtd_nand_read_id(nand) == 0xefaa21);
    /* READ ID with extra dummy clocks exercises transmit DMA without WREN. */
    struct rt_spi_device *flash = (void *)rt_device_find("spi00");
    data[0] = 0x9f;
    CHECK(flash && rt_spi_send(flash, data, 256) == 256);
    CHECK(!rt_mtd_nand_read(nand, 0, data + 1, 2048, RT_NULL, 0));
    for (int i = 1; i <= 2048; i++)
        CHECK(data[i] == 0xff);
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
    rt_kprintf("Audio PASS\nIO PASS\n");
    return 0;
}
