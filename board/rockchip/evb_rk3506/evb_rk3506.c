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
	u8 last_error;
	u8 reserved0;
	u32 image_size;
	u8 image_sha256[SHA256_SUM_LEN];
	u32 crc;
	u8 reserved1[452];
} __packed;

static const char *powerfin_state_name(u8 state)
{
	static const char * const names[] = {
		"Empty", "Ready", "Trial", "Successful", "Promoting", "Promoted"
	};

	return state < ARRAY_SIZE(names) ? names[state] : "Invalid";
}

static const char *powerfin_error_name(u8 error)
{
	static const char * const names[] = {
		"NONE", "SLOT_UNAVAILABLE", "SLOT_READ_FAILED", "SLOT_SHA256_FAILED",
		"STATE_WRITE_FAILED", "NOR_UNAVAILABLE", "NOR_WRITE_FAILED",
		"NOR_READBACK_FAILED", "NOR_VERIFY_FAILED", "PROMOTED_WRITE_FAILED"
	};

	return error < ARRAY_SIZE(names) ? names[error] : "UNKNOWN";
}

static void powerfin_print_sha256(const u8 *digest)
{
	int i;

	for (i = 0; i < SHA256_SUM_LEN; i++)
		printf("%02x", digest[i]);
}

static bool powerfin_seq_newer(u32 candidate, u32 current)
{
	return (u32)(candidate - current) < 0x80000000U;
}

static bool powerfin_bootctrl_valid(const struct powerfin_bootctrl *ctrl)
{
	return !memcmp(ctrl->magic, POWERFIN_BOOTCTRL_MAGIC, 8) &&
		le32_to_cpu(ctrl->version) == POWERFIN_BOOTCTRL_VERSION &&
		ctrl->state <= POWERFIN_SLOT_PROMOTED &&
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
		bool valid;

		if (blk_dread(desc, block, 1, &records[i]) != 1) {
			printf("PowerFin bootctrl: copy=%c read=failed\n", 'A' + i);
			continue;
		}
		valid = powerfin_bootctrl_valid(&records[i]);
		printf("PowerFin bootctrl: copy=%c seq=%u crc=%s\n", 'A' + i,
		       le32_to_cpu(records[i].sequence), valid ? "valid" : "invalid");
		if (!valid)
			continue;
		if (found < 0 || powerfin_seq_newer(le32_to_cpu(records[i].sequence),
						       le32_to_cpu(records[found].sequence)))
			found = i;
	}
	if (found < 0) {
		printf("PowerFin bootctrl: no valid record\n");
		return -EINVAL;
	}
	memcpy(selected, &records[found], sizeof(*selected));
	printf("PowerFin bootctrl: selected=%c seq=%u state=%s tries=%u last_error=%s\n",
	       'A' + found, le32_to_cpu(selected->sequence),
	       powerfin_state_name(selected->state), selected->tries_remaining,
	       powerfin_error_name(selected->last_error));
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
	if (rockchip_get_boot_mode() == BOOT_MODE_RECOVERY) {
		printf("PowerFin boot: requested=Recovery source=SPI-NOR\n");
		return CMD_RET_FAILURE;
	}
	if (!desc || desc->type == DEV_TYPE_UNKNOWN ||
	    powerfin_read_bootctrl(desc, &control_part, &ctrl)) {
		printf("PowerFin boot: candidate=unavailable source=SPI-NOR\n");
		return CMD_RET_FAILURE;
	}
	if ((ctrl.state == POWERFIN_SLOT_READY || ctrl.state == POWERFIN_SLOT_TRIAL) &&
	    ctrl.tries_remaining) {
		u8 old_state = ctrl.state;

		ctrl.state = POWERFIN_SLOT_TRIAL;
		ctrl.tries_remaining--;
		if (powerfin_write_bootctrl(desc, &control_part, &ctrl)) {
			printf("PowerFin bootctrl: transition=%s->Trial write=failed\n",
			       powerfin_state_name(old_state));
			return CMD_RET_FAILURE;
		}
		printf("PowerFin bootctrl: transition=%s->Trial tries=%u write=ok\n",
		       powerfin_state_name(old_state), ctrl.tries_remaining);
	} else if (ctrl.state != POWERFIN_SLOT_SUCCESSFUL &&
		   ctrl.state != POWERFIN_SLOT_PROMOTING) {
		printf("PowerFin boot: state=%s candidate=not-selected source=SPI-NOR\n",
		       powerfin_state_name(ctrl.state));
		return CMD_RET_FAILURE;
	}
	if (part_get_info(desc, POWERFIN_BOOT_SLOT_PART, &slot_part)) {
		printf("PowerFin candidate: partition=p2 error=not-found\n");
		if (ctrl.state == POWERFIN_SLOT_PROMOTING)
			hang();
		return CMD_RET_FAILURE;
	}
	image_size = le32_to_cpu(ctrl.image_size);
	printf("PowerFin candidate: partition=p2 size=%u expected_sha256=", image_size);
	powerfin_print_sha256(ctrl.image_sha256);
	printf("\n");
	blocks = DIV_ROUND_UP(image_size, desc->blksz);
	/*
	 * boot_fit registers its input as FIT_USER.  A malloc buffer belongs to
	 * U-Boot's relocated reservation and is therefore rejected by sysmem as
	 * an overlap.  Use the board's normal kernel loading area instead; the
	 * RK3506 memory layout reserves it below the relocated U-Boot image.
	 */
	image = (char *)env_get_hex("kernel_addr_r", 0x00108000);
	printf("PowerFin candidate: load_addr=%p\n", image);
	if (blk_dread(desc, slot_part.start, blocks, image) != blocks) {
		printf("PowerFin candidate: read=failed\n");
		if (ctrl.state == POWERFIN_SLOT_PROMOTING)
			hang();
		return CMD_RET_FAILURE;
	}
	sha256_csum_wd((u8 *)image, image_size, digest, CHUNKSZ_SHA256);
	if (memcmp(digest, ctrl.image_sha256, sizeof(digest))) {
		printf("PowerFin candidate: sha256=failed actual=");
		powerfin_print_sha256(digest);
		printf("\n");
		if (ctrl.state == POWERFIN_SLOT_PROMOTING) {
			printf("PowerFin boot: state=Promoting NOR=untrusted halt=required\n");
			hang();
		}
		return CMD_RET_FAILURE;
	}
	printf("PowerFin candidate: sha256=verified\n");
	old_bootargs = env_get("bootargs");
	snprintf(bootargs, sizeof(bootargs), "%s powerfin.boot_slot=sd",
		 old_bootargs ? old_bootargs : "");
	env_set("bootargs", bootargs);
	printf("PowerFin boot: state=%s source=SD-p2 tries=%u\n",
	       powerfin_state_name(ctrl.state), ctrl.tries_remaining);
	snprintf(command, sizeof(command), "boot_fit %lx", (ulong)image);
	ret = run_command(command, 0);
	if (ret && ctrl.state == POWERFIN_SLOT_PROMOTING) {
		printf("PowerFin boot: state=Promoting candidate-boot=failed NOR=untrusted\n");
		hang();
	}
	return ret ? CMD_RET_FAILURE : CMD_RET_SUCCESS;
}

U_BOOT_CMD(powerfin_boot, 1, 0, do_powerfin_boot,
	   "boot the verified PowerFin SD candidate when required", "");

void powerfin_try_boot_candidate(void)
{
	/* Run independently of the separately persisted bootcmd environment. */
	do_powerfin_boot(NULL, 0, 0, NULL);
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
