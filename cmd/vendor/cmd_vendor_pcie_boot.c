/*
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2020-2025. All rights reserved.
 */

#include <stdio.h>
#include <command.h>
#include <image.h>
#include <securec.h>
#include <asm/io.h>
#include <asm/arch/platform.h>
#include <linux/delay.h>

#define DDR_SIZE_1G 0x40000000
#define DUMMY_MSG 0

#define US_PER_MS 1000

#define SLAVE_MESG_FLAG 1
#define MASTER_MESG_FLAG 2
#define FLAG_MASK 3
#define ERROR_PCIE_MESG 0XFFFFFFFF

#define MESG_OFFSET 2
#define REG_SYSBOOT10 (SYS_CTRL_REG_BASE + 0x0158)

static void pcie_send_mesg(uint32_t mesg)
{
	uint32_t slave_mesg = (mesg << MESG_OFFSET) | SLAVE_MESG_FLAG;
	writel(slave_mesg, REG_SYSBOOT10);
}

static uint32_t try_pcie_rec_mesg(void)
{
	uint32_t mesg = readl(REG_SYSBOOT10);
	if ((mesg & FLAG_MASK) == MASTER_MESG_FLAG) {
		writel(0x0, REG_SYSBOOT10);
		return mesg >> MESG_OFFSET;
	}

	return ERROR_PCIE_MESG;
}


#define REG_AHB_MISC_BASE				0x10270000
#define PCIE_WRITE_PROTECT (REG_AHB_MISC_BASE + 0x800)
#define PCIE_READ_PROTECT (REG_AHB_MISC_BASE + 0x884)

#define WR_PROTECT_1K_ALIGN 10
#define WR_PROTECT_ALIGN_MASK ((1 << 10) - 1)

static uint32_t pcie_write_protect_start_addr(unsigned int idx)
{
	return PCIE_WRITE_PROTECT + idx * 0x8 + 0x4;
}

static uint32_t pcie_write_protect_end_addr(unsigned int idx)
{
	return PCIE_WRITE_PROTECT + idx * 0x8 + 0x8;
}

static uint32_t pcie_read_protect_start_addr(unsigned int idx)
{
	return PCIE_READ_PROTECT + idx * 0x8 + 0x4;
}

static uint32_t pcie_read_protect_end_addr(unsigned int idx)
{
	return PCIE_READ_PROTECT + idx * 0x8 + 0x8;
}

static void pcie_wr_region_enable(unsigned int ind, unsigned long start, unsigned long end)
{
	unsigned int start_regval = start >> WR_PROTECT_1K_ALIGN;
	unsigned int end_regval = end >> WR_PROTECT_1K_ALIGN;
	if (start & WR_PROTECT_ALIGN_MASK) {
		printf("pcie start addr not aligned\n");
	}

	if (end & WR_PROTECT_ALIGN_MASK) {
		printf("pcie start addr not aligned\n");
	}

	writel(start_regval, pcie_write_protect_start_addr(ind));
	writel(end_regval, pcie_write_protect_end_addr(ind));

	writel(start_regval, pcie_read_protect_start_addr(ind));
	writel(end_regval, pcie_read_protect_end_addr(ind));
}

static int send_msg_and_wait(u32 mesg, const char *log)
{
	unsigned int rec_msg;
	int count = 0;

	pcie_send_mesg(mesg);

	rec_msg = try_pcie_rec_mesg();

	printf("%s\n", log);

	// wait pcie copy finish
	while (rec_msg == ERROR_PCIE_MESG) {
		rec_msg = try_pcie_rec_mesg();
		if (rec_msg != ERROR_PCIE_MESG)
			break;
		udelay(US_PER_MS);
		count++;

		if ((count %= US_PER_MS) == 0)
			printf(".");
	}

	return 0;
}

static int get_image_from_pcie(void)
{
	pcie_wr_region_enable(0, PHYS_SDRAM_1, (unsigned long)PHYS_SDRAM_1 + (unsigned long)DDR_SIZE_1G);
	return send_msg_and_wait(DUMMY_MSG, "\nwait for image from pcie");
}

static int do_pcieboot(struct cmd_tbl *cmdtp, int flag, int argc, char* const argv[])
{
	get_image_from_pcie();
	return 0;
}

U_BOOT_CMD(pcieboot,  1,  1,  do_pcieboot,
	"Loads kernel and rootfs from the PCIe bus.\n\n",
	""
);
