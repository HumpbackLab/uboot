/*
 * SPDX-License-Identifier:     GPL-2.0+
 *
 * (C) Copyright 2024 Rockchip Electronics Co., Ltd
 */

#include <common.h>
#include <dwc3-uboot.h>
#include <fs.h>
#include <boot_rkimg.h>
#include <usb.h>

#if defined(CONFIG_POWERFIN_AUTO_RECOVERY) && !defined(CONFIG_SPL_BUILD)
static bool powerfin_marker_exists(const char *partition, int fs_type,
				   const char *path)
{
	if (fs_set_blk_dev("mmc", partition, fs_type))
		return false;

	return fs_exists(path) == 1;
}

const char *board_fit_config_name(void)
{
	if (rockchip_get_boot_mode() == BOOT_MODE_RECOVERY) {
		printf("PowerFin: recovery requested, selecting conf-recovery\n");
		return "conf-recovery";
	}

	if (!powerfin_marker_exists("0:1", FS_TYPE_FAT,
				    "/powerfin-layout")) {
		printf("PowerFin: SD FAT marker missing, selecting conf-recovery\n");
		return "conf-recovery";
	}

	if (!powerfin_marker_exists("0:2", FS_TYPE_EXT,
				    "/etc/powerfin-release")) {
		printf("PowerFin: SD rootfs marker missing, selecting conf-recovery\n");
		return "conf-recovery";
	}

	printf("PowerFin: SD markers valid, selecting conf-normal\n");
	return "conf-normal";
}
#endif
