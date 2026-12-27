/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

#include <dfs_fs.h>
#include <fcntl.h>
#include <unistd.h>
static int sdfile(void)
{
    const char *path = "/rttd213.tmp";
    struct dfs_filesystem *fs = dfs_filesystem_lookup(path);
    rt_device_t dev = rt_device_find("sd0");
    if (!dev || !fs || fs->dev_id != dev)
    {
        rt_kprintf("mount sd0 / elm first\n");
        return -1;
    }
    static unsigned char block[4097];
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
    {
        rt_kprintf("cannot create %s exclusively\n", path);
        return -1;
    }
    int count = 0;
    for (int i = 0; i < 256; i++)
    {
        for (int j = 0; j < 4096; j++)
        {
            block[1 + j] = (i * 37 + j * 13 + (j >> 8)) & 255;
        }
        if (write(fd, block + 1, 4096) != 4096)
        {
            break;
        }
        count++;
    }
    int rc = close(fd);
    int checked = 0;
    if (rc == 0 && count == 256 && (fd = open(path, O_RDONLY)) >= 0)
    {
        for (int i = 0; i < 256; i++)
        {
            rt_memset(block, 0, sizeof(block));
            if (read(fd, block + 1, 4096) != 4096)
            {
                break;
            }
            int j;
            for (j = 0; j < 4096; j++)
            {
                if (block[1 + j] != ((i * 37 + j * 13 + (j >> 8)) & 255))
                {
                    break;
                }
            }
            if (j != 4096)
            {
                break;
            }
            checked++;
        }
        rc = close(fd);
    }
    int removed = unlink(path);
    rt_kprintf("SD file 4K blocks written=%d checked=%d close=%d unlink=%d\n", count, checked, rc, removed);
    return checked == 256 && !rc && !removed ? 0 : -1;
}
MSH_CMD_EXPORT(sdfile, Verify a new temporary 1 MiB file on sd0);
