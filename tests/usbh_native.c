/* SPDX-License-Identifier: Apache-2.0 */
/* QEMU only. Read a known file from a disposable FAT16 disk. */
#include <rtdevice.h>
#include <fcntl.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { rt_kprintf("USB FAIL %d %s\n", __LINE__, #expr); return -1; } } while (0)

rt_align(64) static rt_uint8_t sector[1024];

int main(void)
{
    int fd = -1;

    /* Wait for the MSC worker to mount the volume before accessing it. */
    for (int i = 0; fd < 0 && i < 100; i++)
    {
        rt_thread_mdelay(100);
        fd = open("/AIC.BIN", O_RDONLY);
    }
    CHECK(fd >= 0);
    CHECK(read(fd, sector, sizeof(sector)) == sizeof(sector));
    CHECK(close(fd) == 0);
    for (int i = 0; i < sizeof(sector); i++)
    {
        CHECK(sector[i] == (rt_uint8_t)i);
    }
    rt_kprintf("USB PASS\n");
    return 0;
}
