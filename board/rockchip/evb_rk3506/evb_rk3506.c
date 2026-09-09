/*
 * SPDX-License-Identifier:     GPL-2.0+
 *
 * (C) Copyright 2024 Rockchip Electronics Co., Ltd
 */

#include <common.h>
#include <dwc3-uboot.h>
#include <environment.h>
#include <fs.h>
#include <boot_rkimg.h>
#include <usb.h>

DECLARE_GLOBAL_DATA_PTR;

#if defined(CONFIG_POWERFIN_AUTO_RECOVERY) && !defined(CONFIG_SPL_BUILD)
enum powerfin_boot_target {
	POWERFIN_BOOT_RECOVERY,
	POWERFIN_BOOT_PX4,
	POWERFIN_BOOT_BETAFLIGHT,
};

static bool powerfin_marker_exists(const char *partition, int fs_type,
				   const char *path)
{
	if (fs_set_blk_dev("mmc", partition, fs_type))
		return false;

	return fs_exists(path) == 1;
}

static enum powerfin_boot_target powerfin_get_boot_target(void)
{
	if (rockchip_get_boot_mode() == BOOT_MODE_RECOVERY) {
		printf("PowerFin: boot target is recovery/PFC\n");
		return POWERFIN_BOOT_RECOVERY;
	}

	if (powerfin_marker_exists("0:1", FS_TYPE_FAT,
				   "/powerfin-layout") &&
	    powerfin_marker_exists("0:2", FS_TYPE_EXT,
				   "/etc/powerfin-release")) {
		printf("PowerFin: boot target is PX4/Linux (SD card)\n");
		return POWERFIN_BOOT_PX4;
	}

	printf("PowerFin: boot target is Betaflight/CPU2 (no valid SD card)\n");
	return POWERFIN_BOOT_BETAFLIGHT;
}

bool board_should_boot_amp(void)
{
	return powerfin_get_boot_target() == POWERFIN_BOOT_BETAFLIGHT;
}

const char *board_fit_config_name(void)
{
	switch (powerfin_get_boot_target()) {
	case POWERFIN_BOOT_PX4:
		printf("PowerFin: selecting conf-normal for PX4/Linux\n");
		return "conf-normal";
	case POWERFIN_BOOT_RECOVERY:
		printf("PowerFin: selecting conf-recovery for PFC\n");
		return "conf-recovery";
	case POWERFIN_BOOT_BETAFLIGHT:
	default:
		/* A successful BF boot powers CPU0 down before this point. */
		printf("PowerFin: BF returned; selecting recovery\n");
		return "conf-recovery";
	}
}

#ifdef CONFIG_ENV_IS_IN_SPI_FLASH
int rk_board_late_init(void)
{
	int ret;

	if (gd->env_valid != ENV_INVALID)
		return 0;

	printf("PowerFin: initializing redundant board configuration\n");
	ret = env_save();
	if (ret)
		printf("PowerFin: failed to initialize board configuration: %d\n",
		       ret);

	/* A boardcfg write failure must not prevent booting with defaults. */
	return 0;
}
#endif
#endif
