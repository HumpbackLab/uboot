/*
 * SPDX-License-Identifier:     GPL-2.0+
 *
 * (C) Copyright 2024 Rockchip Electronics Co., Ltd
 */

#include <common.h>
#include <blk.h>
#include <command.h>
#include <malloc.h>
#include <part.h>
#include <u-boot/crc.h>
#include <u-boot/sha256.h>
#include <dwc3-uboot.h>
#include <environment.h>
#include <fs.h>
#include <boot_rkimg.h>
#include <usb.h>

DECLARE_GLOBAL_DATA_PTR;

#if defined(CONFIG_POWERFIN_AUTO_RECOVERY) && !defined(CONFIG_SPL_BUILD)
#define POWERFIN_BOOT_SLOT_PART 2
#define POWERFIN_BOOTCTRL_PART 3
#define POWERFIN_BOOT_SLOT_SIZE (8 * 1024 * 1024)
#define POWERFIN_BOOTCTRL_MAGIC "PFBCTRL"
#define POWERFIN_BOOTCTRL_VERSION 1

enum powerfin_slot_state {
	POWERFIN_SLOT_EMPTY = 0, POWERFIN_SLOT_READY = 1,
	POWERFIN_SLOT_TRIAL = 2, POWERFIN_SLOT_SUCCESSFUL = 3,
	POWERFIN_SLOT_PROMOTING = 4, POWERFIN_SLOT_PROMOTED = 5,
};

struct powerfin_bootctrl {
	u8 magic[8];
	u32 version;
	u32 sequence;
	u8 state;
	u8 tries_remaining;
	u8 reserved0[2];
	u32 image_size;
	u8 image_sha256[SHA256_SUM_LEN];
	u32 crc;
	u8 reserved1[452];
} __packed;

static bool powerfin_seq_newer(u32 candidate, u32 current)
{
	return (u32)(candidate - current) < 0x80000000U;
}

static bool powerfin_bootctrl_valid(const struct powerfin_bootctrl *ctrl)
{
	return !memcmp(ctrl->magic, POWERFIN_BOOTCTRL_MAGIC, 8) &&
		le32_to_cpu(ctrl->version) == POWERFIN_BOOTCTRL_VERSION &&
		le32_to_cpu(ctrl->crc) == crc32(0, (const u8 *)ctrl, 56) &&
		le32_to_cpu(ctrl->image_size) > 0 &&
		le32_to_cpu(ctrl->image_size) <= POWERFIN_BOOT_SLOT_SIZE;
}

static int powerfin_read_bootctrl(struct blk_desc *desc,
				  disk_partition_t *part,
				  struct powerfin_bootctrl *selected)
{
	struct powerfin_bootctrl records[2];
	int found = -1, i;

	if (part_get_info(desc, POWERFIN_BOOTCTRL_PART, part))
		return -ENOENT;
	for (i = 0; i < 2; i++) {
		lbaint_t block = part->start + (i * 4096) / desc->blksz;

		if (blk_dread(desc, block, 1, &records[i]) != 1 ||
		    !powerfin_bootctrl_valid(&records[i]))
			continue;
		if (found < 0 || powerfin_seq_newer(le32_to_cpu(records[i].sequence),
						       le32_to_cpu(records[found].sequence)))
			found = i;
	}
	if (found < 0)
		return -EINVAL;
	memcpy(selected, &records[found], sizeof(*selected));
	return 0;
}

static int powerfin_write_bootctrl(struct blk_desc *desc,
				   const disk_partition_t *part,
				   struct powerfin_bootctrl *ctrl)
{
	u32 sequence = le32_to_cpu(ctrl->sequence) + 1;
	lbaint_t block;

	ctrl->sequence = cpu_to_le32(sequence);
	ctrl->crc = cpu_to_le32(crc32(0, (const u8 *)ctrl, 56));
	block = part->start + ((sequence & 1) * 4096) / desc->blksz;
	return blk_dwrite(desc, block, 1, ctrl) == 1 ? 0 : -EIO;
}

static int do_powerfin_boot(cmd_tbl_t *cmdtp, int flag, int argc,
			    char *const argv[])
{
	struct powerfin_bootctrl ctrl;
	disk_partition_t control_part, slot_part;
	struct blk_desc *desc = blk_get_dev("mmc", 0);
	u8 digest[SHA256_SUM_LEN];
	char *image;
	u32 image_size;
	lbaint_t blocks;
	const char *old_bootargs;
	char bootargs[CONFIG_SYS_CBSIZE];
	char command[48];
	int ret;

	/* A user-requested recovery boot must always use the trusted NOR image. */
	if (rockchip_get_boot_mode() == BOOT_MODE_RECOVERY)
		return CMD_RET_FAILURE;
	if (!desc || desc->type == DEV_TYPE_UNKNOWN ||
	    powerfin_read_bootctrl(desc, &control_part, &ctrl))
		return CMD_RET_FAILURE;
	if ((ctrl.state == POWERFIN_SLOT_READY || ctrl.state == POWERFIN_SLOT_TRIAL) &&
	    ctrl.tries_remaining) {
		ctrl.state = POWERFIN_SLOT_TRIAL;
		ctrl.tries_remaining--;
		if (powerfin_write_bootctrl(desc, &control_part, &ctrl))
			return CMD_RET_FAILURE;
	} else if (ctrl.state != POWERFIN_SLOT_SUCCESSFUL &&
		   ctrl.state != POWERFIN_SLOT_PROMOTING) {
		return CMD_RET_FAILURE;
	}
	if (part_get_info(desc, POWERFIN_BOOT_SLOT_PART, &slot_part))
		return CMD_RET_FAILURE;
	image_size = le32_to_cpu(ctrl.image_size);
	blocks = DIV_ROUND_UP(image_size, desc->blksz);
	image = memalign(ARCH_DMA_MINALIGN, blocks * desc->blksz);
	if (!image)
		return CMD_RET_FAILURE;
	if (blk_dread(desc, slot_part.start, blocks, image) != blocks) {
		free(image);
		return CMD_RET_FAILURE;
	}
	sha256_csum_wd((u8 *)image, image_size, digest, CHUNKSZ_SHA256);
	if (memcmp(digest, ctrl.image_sha256, sizeof(digest))) {
		printf("PowerFin: boot_b SHA-256 mismatch\n");
		free(image);
		return CMD_RET_FAILURE;
	}
	old_bootargs = env_get("bootargs");
	snprintf(bootargs, sizeof(bootargs), "%s powerfin.boot_slot=sd",
		 old_bootargs ? old_bootargs : "");
	env_set("bootargs", bootargs);
	printf("PowerFin: booting verified SD candidate (state %u, tries %u)\n",
	       ctrl.state, ctrl.tries_remaining);
	snprintf(command, sizeof(command), "boot_fit %lx", (ulong)image);
	ret = run_command(command, 0);
	free(image);
	return ret ? CMD_RET_FAILURE : CMD_RET_SUCCESS;
}

U_BOOT_CMD(powerfin_boot, 1, 0, do_powerfin_boot,
	   "boot the verified PowerFin SD candidate when required", "");

void powerfin_prepare_bootcmd(void)
{
	/*
	 * The environment is stored separately from the U-Boot image, so an
	 * update cannot rely on CONFIG_BOOTCOMMAND replacing an older saved
	 * bootcmd.  Keep the board-owned candidate selector in the live
	 * environment on every boot without persisting a new environment.
	 */
	env_set("bootcmd", "powerfin_boot; boot_fit;");
}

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
	    powerfin_marker_exists("0:4", FS_TYPE_EXT,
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
