/*
 * (C) Copyright 2019 Rockchip Electronics Co., Ltd
 *
 * SPDX-License-Identifier:     GPL-2.0+
 */

#include <common.h>
#include <android_ab.h>
#include <bootm.h>
#include <boot_rkimg.h>
#include <image.h>
#include <malloc.h>
#include <sysmem.h>
#include <asm/arch/fit.h>

DECLARE_GLOBAL_DATA_PTR;

#ifdef CONFIG_POWERFIN_AUTO_RECOVERY
static void powerfin_append_fit_overlay(char *fit_addr, size_t fit_addr_size,
					const char *overlay)
{
	size_t len = strlen(fit_addr);

	if (len < fit_addr_size)
		snprintf(fit_addr + len, fit_addr_size - len, "#%s", overlay);
}

static void powerfin_append_fit_overlays(char *fit_addr, size_t fit_addr_size,
					 const char *config_name)
{
	const char *mode;

	/* Recovery must always use its fixed, known-good device tree. */
	if (strcmp(config_name, "conf-normal"))
		return;

	mode = env_get("powerfin_motor_mode");
	if (mode && !strcmp(mode, "pwm")) {
		powerfin_append_fit_overlay(fit_addr, fit_addr_size, "motor-pwm");
		printf("PowerFin: applying motor-pwm device-tree overlay\n");
	}

	mode = env_get("powerfin_dshot_mode");
	if (mode && !strcmp(mode, "normal")) {
		powerfin_append_fit_overlay(fit_addr, fit_addr_size,
					    "dshot-normal");
		printf("PowerFin: applying dshot-normal device-tree overlay\n");
	}

	mode = env_get("powerfin_spi1_mode");
	if (mode && !strcmp(mode, "pwm")) {
		powerfin_append_fit_overlay(fit_addr, fit_addr_size, "spi1-pwm");
		printf("PowerFin: applying spi1-pwm device-tree overlay\n");
	}
}
#endif

static void *do_boot_fit_storage(ulong *size)
{
	return fit_image_load_bootables(size);
}

static void *do_boot_fit_ram(char *const argv[], ulong *data_size)
{
	void *fit;
	int size;

	fit = (void *)simple_strtoul(argv[1], NULL, 16);
	if (!fit || fdt_check_header(fit)) {
		FIT_I("Invalid header\n");
		return NULL;
	}

	size = fit_image_get_bootables_size(fit);
	if (!size) {
		FIT_I("Failed to get bootable image size\n");
		return NULL;
	}

	/* reserve this full FIT image */
	if (!sysmem_alloc_base(MEM_FIT_USER,
			       (phys_addr_t)fit, ALIGN(size, 512)))
		return NULL;

	*data_size = size;

	return fit;
}

/*
 * argc == 1:
 *	FIT image is loaded from storage(eg. CONFIG_BOOTCOMMAND).
 *
 * argc == 2:
 *	FIT image is already in ram, the booflow is:
 *		CLI cmd "bootm <fit_addr>" => do_bootm() =>
 *		board_do_bootm() => boot_fit <fit_addr>
 */
static int do_boot_fit(cmd_tbl_t *cmdtp, int flag, int argc, char *const argv[])
{
	char *bootm_args[1];
	char fit_addr[96];
	const char *config_name;
	ulong size;
	void *fit;
	int ret;

	if (argc > 2)
		return CMD_RET_USAGE;

	printf("## Booting FIT Image ");

	if (argc == 1)
		fit = do_boot_fit_storage(&size);
	else
		fit = do_boot_fit_ram(argv, &size);

	if (!fit) {
		FIT_I("No FIT image\n");
		goto out;
	}

	if (fdt_check_header(fit)) {
		FIT_I("Invalid FIT format\n");
		goto out;
	}

	/* fixup entry/load and alloc sysmem */
	if (fit_image_pre_process(fit))
		goto out;

	env_set("bootm-no-reloc", "y");
	config_name = fit_image_get_config();
	if (config_name)
		snprintf(fit_addr, sizeof(fit_addr), "0x%lx#%s",
			 (ulong)fit, config_name);
	else
		snprintf(fit_addr, sizeof(fit_addr), "0x%lx", (ulong)fit);
#ifdef CONFIG_POWERFIN_AUTO_RECOVERY
	if (config_name)
		powerfin_append_fit_overlays(fit_addr, sizeof(fit_addr),
					     config_name);
#endif
	bootm_args[0] = fit_addr;

	printf("at %s with size 0x%08lx\n", fit_addr, size);

#ifdef CONFIG_ANDROID_AB
	char slot_suffix[3] = {0};
	char slot_info[21] = "android_slotsufix=";

	if (ab_get_slot_suffix(slot_suffix))
		goto out;

	strcat(slot_info, slot_suffix);
	env_update("bootargs", slot_info);
#endif

	ret = do_bootm_states(NULL, 0, ARRAY_SIZE(bootm_args), bootm_args,
		BOOTM_STATE_START |
		BOOTM_STATE_FINDOS | BOOTM_STATE_FINDOTHER |
		BOOTM_STATE_LOADOS |
#ifdef CONFIG_SYS_BOOT_RAMDISK_HIGH
		BOOTM_STATE_RAMDISK |
#endif
		BOOTM_STATE_OS_PREP | BOOTM_STATE_OS_FAKE_GO |
		BOOTM_STATE_OS_GO, &images, 1);

	if (ret && argc != 1) {
		fit_image_fail_process(fit);
		goto out;
	}

	return CMD_RET_SUCCESS;
out:
	return CMD_RET_FAILURE;
}

U_BOOT_CMD_ALWAYS(
	boot_fit,  2,     1,      do_boot_fit,
	"Boot FIT Image from memory or boot/recovery partition",
	"boot_fit [addr]"
);
