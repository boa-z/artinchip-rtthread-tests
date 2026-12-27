/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

#include <stdlib.h>

#include <drivers/dev_audio.h>
static void soundstat(void)
{
    rt_kprintf("PA7 cfg=%08x level=%d PE11 cfg=%08x mixer=%08x DVC=%08x IF=%08x\n",
               HWREG32(0x1870009c), (HWREG32(0x18700004) >> 7) & 1, HWREG32(0x187004ac),
               HWREG32(0x1861001c), HWREG32(0x18610020), HWREG32(0x18610024));
    rt_kprintf("SDM=%08x PWM=%08x FADE=%08x VOL=%08x GLOBE=%08x FIFO=%08x\n",
               HWREG32(0x18610028), HWREG32(0x1861002c), HWREG32(0x18610058), HWREG32(0x1861005c),
               HWREG32(0x18610060), HWREG32(0x1861003c));
}
static int tone(int argc, char **argv)
{
    static rt_int16_t pcm[2048];
    int rate = argc > 1 ? atoi(argv[1]) : 48000;
    rt_device_t dev = rt_device_find("sound0");
    struct rt_audio_caps caps = { AUDIO_TYPE_OUTPUT, AUDIO_DSP_PARAM, .udata.config = { rate, 2, 16 } };
    if (!dev || rt_device_open(dev, RT_DEVICE_OFLAG_WRONLY))
    {
        return -1;
    }
    int rc = rt_device_control(dev, AUDIO_CTL_CONFIGURE, &caps);
    rt_tick_t start = rt_tick_get();
    int volume = argc > 2 ? atoi(argv[2]) : 95;
    caps.main_type = AUDIO_TYPE_MIXER;
    caps.sub_type = AUDIO_MIXER_VOLUME;
    caps.udata.value = volume;
    if (!rc)
    {
        rc = rt_device_control(dev, AUDIO_CTL_CONFIGURE, &caps);
    }
    int frames = rc ? 0 : 2 * rate;
    while (!rc && frames > 0)
    {
        int n = frames > 1024 ? 1024 : frames;
        for (int i = 0; i < n; i++)
        {
            int phase = ((2 * rate - frames + i) * 500 % rate) * 80 / rate;
            pcm[2 * i] = pcm[2 * i + 1] = ((phase < 40 ? phase : 80 - phase) - 20) * 400;
        }
        if (rt_device_write(dev, 0, pcm, n * 4) != n * 4)
        {
            rc = -2;
        }
        frames -= n;
#ifdef BSP_USING_W25N01GV
        if (frames == 2 * rate - 8192)
        {
            soundstat();
        }
#endif
    }
    /* The audio core does not propagate playback errors through close. */
    int stream = AUDIO_STREAM_REPLAY;
    int stop = rt_device_control(dev, AUDIO_CTL_STOP, &stream);
    int close = rt_device_close(dev);
    rt_kprintf("tone %d rc=%d stop=%d close=%d ticks=%d count=%u PA=%d\n",
               rate, rc, stop, close, (int)(rt_tick_get() - start),
               HWREG32(0x1861004c), (HWREG32(0x18700004) >> 7) & 1);
    if (rc)
    {
        return rc;
    }
    return stop ? stop : close;
}
MSH_CMD_EXPORT(tone, play 500 Hz at selected sample rate);
