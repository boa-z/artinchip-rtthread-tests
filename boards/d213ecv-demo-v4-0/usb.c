/* SPDX-License-Identifier: Apache-2.0 */

#include "checks.h"

static rt_uint32_t disk_le32(const rt_uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((rt_uint32_t)p[3] << 24);
}

static const char *volume_hint(const rt_uint8_t *sector)
{
    if (!rt_memcmp(sector + 3, "EXFAT   ", 8))
    {
        return "exFAT";
    }
    if (!rt_memcmp(sector + 3, "NTFS    ", 8))
    {
        return "NTFS";
    }
    if (!rt_memcmp(sector + 82, "FAT32   ", 8))
    {
        return "FAT32";
    }
    if (!rt_memcmp(sector + 54, "FAT16   ", 8))
    {
        return "FAT16";
    }
    if (!rt_memcmp(sector + 54, "FAT12   ", 8))
    {
        return "FAT12";
    }
    if (!rt_memcmp(sector + 54, "FAT     ", 8))
    {
        return "FAT";
    }
    if (!rt_memcmp(sector, "EFI PART", 8))
    {
        return "GPT header";
    }
    return RT_NULL;
}

static int usbcheck(void)
{
    struct rt_device_blk_geometry geo = { 0 };
    rt_device_t dev = rt_device_find("/dev/sda");
    rt_uint8_t *buf = RT_NULL;
    if (!dev)
    {
        rt_kprintf("/dev/sda missing\n");
        return -RT_ERROR;
    }
    rt_kprintf("/dev/sda refs=%u\n", dev->ref_count);
    if (dev->ref_count)
    {
        rt_kprintf("In use, run ls / and df or unmount first\n");
        return -RT_EBUSY;
    }
    int rc = rt_device_open(dev, RT_DEVICE_OFLAG_RDONLY);
    if (rc)
    {
        rt_kprintf("MSC open rc=%d\n", rc);
        return rc;
    }
    rc = rt_device_control(dev, RT_DEVICE_CTRL_BLK_GETGEOME, &geo);
    rt_kprintf("MSC geometry rc=%d sectors=%u bytes/sector=%u\n", rc, (unsigned)geo.sector_count, geo.bytes_per_sector);
    if (rc || !geo.sector_count || geo.bytes_per_sector < 512 || geo.bytes_per_sector > 4096)
    {
        rc = -RT_EINVAL;
        goto out;
    }
    buf = rt_malloc_align(2 * geo.bytes_per_sector, 64);
    if (!buf)
    {
        rc = -RT_ENOMEM;
        goto out;
    }
    rt_uint8_t *vbr = buf + geo.bytes_per_sector;
    if (rt_device_read(dev, 0, buf, 1) != 1 || rt_device_read(dev, 0, vbr, 1) != 1)
    {
        rt_kprintf("MSC LBA0 read failed\n");
        rc = -RT_EIO;
        goto out;
    }
    if (rt_memcmp(buf, vbr, geo.bytes_per_sector))
    {
        rt_kprintf("MSC LBA0 inconsistent\n");
        rc = -RT_EIO;
        goto out;
    }
    const char *hint = volume_hint(buf);
    rt_kprintf("MSC LBA0 repeat OK signature=%02x%02x hint=%s\n", buf[510], buf[511], hint ? hint : "unknown");
    if (hint || buf[510] != 0x55 || buf[511] != 0xaa)
    {
        goto out;
    }
    for (int i = 0; i < 4; i++)
    {
        rt_uint8_t *entry = buf + 446 + 16 * i;
        unsigned lba = disk_le32(entry + 8);
        if (!entry[4] || !lba || lba >= geo.sector_count)
        {
            continue;
        }
        if (rt_device_read(dev, lba, vbr, 1) != 1)
        {
            rt_kprintf("LBA %u read failed\n", lba);
            rc = -RT_EIO;
            break;
        }
        hint = volume_hint(vbr);
        rt_kprintf("MBR%d type=%02x LBA=%u hint=%s\n", i, entry[4], lba, hint ? hint : "unknown");
    }
out:
    if (buf)
    {
        rt_free_align(buf);
    }
    rt_device_close(dev);
    return rc;
}
MSH_CMD_EXPORT(usbcheck, Read USB sector and partition signatures);
