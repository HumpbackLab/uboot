/*
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2020-2023. All rights reserved.
 */

#include <common.h>
#include <exports.h>
#include <asm/io.h>
#include <fmc_common.h>
#include <linux/mtd/nand.h>
#include <linux/mtd/fmc_spi_ids.h>
#include <linux/mtd/fmc100.h>
#include "nfc_common.h"

#define SPI_NAND_ID_TAB_VER     "2.7"

static void fmc100_spi_nand_search_rw(struct spi_nand_info *spiinfo,
				struct spi_op *spiop_rw, u_int iftype,
				u_int max_dummy, int rw_type)
{
	int ix = 0;
	struct spi_op **spiop = NULL;
	struct spi_op **fitspiop = NULL;

	for (fitspiop = spiop = (rw_type ? spiinfo->write : spiinfo->read);
	     (*spiop) && ix < MAX_SPI_OP; spiop++, ix++)
		if (((*spiop)->iftype & iftype) &&
		((*spiop)->dummy <= max_dummy) &&
		((*fitspiop)->iftype < (*spiop)->iftype))
			fitspiop = spiop;

	if (memcpy_s(spiop_rw, sizeof(struct spi_op), (*fitspiop), sizeof(struct spi_op)))
		printf("ERR:memcpy_s fail %s %d", __func__, __LINE__);
}

static void fmc100_spi_nand_get_erase(struct spi_nand_info *spiinfo,
				struct spi_op *spiop_erase)
{
	int ix;

	spiop_erase->size = 0;
	for (ix = 0; ix < MAX_SPI_OP; ix++) {
		if (spiinfo->erase[ix] == NULL)
			break;
		if (spiinfo->erasesize == spiinfo->erase[ix]->size) {
			if (memcpy_s(&spiop_erase[ix], sizeof(struct spi_op),
				spiinfo->erase[ix], sizeof(struct spi_op)))
				printf("ERR:memcpy_s fail %s %d", __func__, __LINE__);
			break;
		}
	}
}

static void fmc100_map_spi_op(struct fmc_spi *spi)
{
	unsigned char ix;

	const int iftype_read[] = {
		SPI_IF_READ_STD,    IF_TYPE_STD,
		SPI_IF_READ_FAST,   IF_TYPE_STD,
		SPI_IF_READ_DUAL,   IF_TYPE_DUAL,
		SPI_IF_READ_DUAL_ADDR,  IF_TYPE_DIO,
		SPI_IF_READ_QUAD,   IF_TYPE_QUAD,
		SPI_IF_READ_QUAD_ADDR,  IF_TYPE_QIO,
		0,          0,
	};
	const int iftype_write[] = {
		SPI_IF_WRITE_STD,   IF_TYPE_STD,
		SPI_IF_WRITE_QUAD,  IF_TYPE_QUAD,
		0,          0,
	};
	const char *if_str[] = {"STD", "DUAL", "DIO", "QUAD", "QIO"};

	if (!spi->write || !spi->read || !spi->erase) {
		printf("spi nand ids err:spi->func is null!\n");
		return;
	}
	fmc_pr(BT_DBG, "\t||*-Start Get SPI operation iftype & clock\n");
	/* the element with an even number of arrays, so increase is 2 */
	for (ix = 0; iftype_write[ix]; ix += 2) {
		if (spi->write->iftype == iftype_write[ix]) {
			spi->write->iftype = iftype_write[ix + 1];
			break;
		}
	}
	fmc_get_fmc_best_2x_clock(&spi->write->clock);
	fmc_pr(BT_DBG, "\t|||-Get best write iftype: %s clock type: %d\n",
	       if_str[spi->write->iftype],
	       get_fmc_clk_type(spi->write->clock));
	/* the element with an even number of arrays, so increase is 2 */
	for (ix = 0; iftype_read[ix]; ix += 2) {
		if (spi->read->iftype == iftype_read[ix]) {
			spi->read->iftype = iftype_read[ix + 1];
			break;
		}
	}
	fmc_get_fmc_best_2x_clock(&spi->read->clock);
	fmc_pr(BT_DBG, "\t|||-Get best read iftype: %s clock type: %d\n",
	       if_str[spi->read->iftype],
	       get_fmc_clk_type(spi->read->clock));

	fmc_get_fmc_best_2x_clock(&spi->erase->clock);
	spi->erase->iftype = IF_TYPE_STD;
	fmc_pr(BT_DBG, "\t|||-Get best erase iftype: %s clock type: %d\n",
	       if_str[spi->erase->iftype],
	       get_fmc_clk_type(spi->erase->clock));

	fmc_pr(BT_DBG, "\t||*-End Get SPI operation iftype & clock\n");
}

static char fmc100_disable_wr_protect(struct fmc_spi* const spi, unsigned int* const reg)
{
	char ret;

	ret = spi_nand_feature_op(spi, GET_OP, PROTECT_ADDR, reg);
	if (ret) {
		printf("get protect reg failed!\n");
		return ret;
	}
	fmc_pr(BT_DBG, "\t||-Get protect status[%#x]: %#x\n", PROTECT_ADDR, *reg);
	if (any_bp_enable(*reg)) {
		*reg &= ~ALL_BP_MASK;
		ret = spi_nand_feature_op(spi, SET_OP, PROTECT_ADDR, reg);
		if (ret) {
			printf("set protect reg failed!\n");
			return ret;
		}
		fmc_pr(BT_DBG, "\t||-Set [%#x]FT %#x\n", PROTECT_ADDR, *reg);

		spi->driver->wait_ready(spi);

		ret = spi_nand_feature_op(spi, GET_OP, PROTECT_ADDR, reg);
		if (ret) {
			printf("get protect reg failed!\n");
			return ret;
		}
		fmc_pr(BT_DBG, "\t||-Check BP disable result: %#x\n", *reg);
		if (any_bp_enable(*reg))
			db_msg("Error: Write protection disable failed!\n");
	}

	return ret;
}

static char fmc100_disable_inner_ecc(struct fmc_spi* const spi, unsigned int* const reg)
{
	char ret;

	ret = spi_nand_feature_op(spi, GET_OP, FEATURE_ADDR, reg);
	if (ret) {
		printf("get feature reg failed!\n");
		return ret;
	}
	fmc_pr(BT_DBG, "\t||-Get feature status[%#x]: %#x\n", FEATURE_ADDR, *reg);
	if (*reg & FEATURE_ECC_ENABLE) {
		*reg &= ~FEATURE_ECC_ENABLE;
		ret = spi_nand_feature_op(spi, SET_OP, FEATURE_ADDR, reg);
		if (ret) {
			printf("set feature reg failed!\n");
			return ret;
		}
		fmc_pr(BT_DBG, "\t||-Set [%#x]FT: %#x\n", FEATURE_ADDR, *reg);

		spi->driver->wait_ready(spi);

		ret = spi_nand_feature_op(spi, GET_OP, FEATURE_ADDR, reg);
		if (ret) {
			printf("get feature reg failed!\n");
			return ret;
		}
		fmc_pr(BT_DBG, "\t||-Check internal ECC disable result: %#x\n",
		       *reg);
		if (*reg & FEATURE_ECC_ENABLE)
			db_msg("Error: Chip internal ECC disable failed!\n");
	}

	return ret;
}

static void fmc100_spi_ids_probe(struct fmc_host *host,
				struct spi_nand_info *spi_dev)
{
	unsigned int reg;
	struct fmc_spi *spi = host->spi;
	unsigned char *fmc_cs = get_cs_number(host->cmd_op.cs);
	char ret;

	fmc_pr(BT_DBG, "\t|*-Start match SPI operation & chip init\n");

	spi->host = host;
	spi->name = spi_dev->name;
	spi->driver = spi_dev->driver;

	fmc100_spi_nand_search_rw(spi_dev, spi->read,
			FMC_SPI_NAND_SUPPORT_READ,
			FMC_SPI_NAND_SUPPORT_MAX_DUMMY, RW_OP_READ);
	fmc_pr(BT_DBG, "\t||-Save spi->read op cmd:%#x\n", spi->read->cmd);

	fmc100_spi_nand_search_rw(spi_dev, spi->write,
				FMC_SPI_NAND_SUPPORT_WRITE,
				FMC_SPI_NAND_SUPPORT_MAX_DUMMY, RW_OP_WRITE);
	fmc_pr(BT_DBG, "\t||-Save spi->write op cmd:%#x\n", spi->write->cmd);

	fmc100_spi_nand_get_erase(spi_dev, spi->erase);
	fmc_pr(BT_DBG, "\t||-Save spi->erase op cmd:%#x\n", spi->erase->cmd);

	fmc100_map_spi_op(spi);

	spi->driver->qe_enable(spi);

	/* Disable write protection */
	ret = fmc100_disable_wr_protect(spi, &reg);
	if (ret)
		return;

	/* Disable chip internal ECC */
	ret = fmc100_disable_inner_ecc(spi, &reg);
	if (ret)
		return;

	(*fmc_cs)++;

	fmc_pr(BT_DBG, "\t|*-End match SPI operation & chip init\n");
}

static struct nand_flash_dev spi_nand_dev;

static struct nand_flash_dev *spi_nand_get_flash_info(struct mtd_info *mtd,
				struct nand_chip *chip, unsigned char *id)
{
	unsigned char ix;
	int len;
	char buffer[TMP_BUF_LEN] = {0};
	struct fmc_host *host = chip->priv;
	struct spi_nand_info *spi_dev = fmc_spi_nand_flash_table;
	struct nand_flash_dev *type = &spi_nand_dev;
	int ret;

	fmc_pr(BT_DBG, "\t*-Start find SPI Nand flash\n");

	ret = sprintf_s(buffer, TMP_BUF_LEN, "SPI Nand(cs %d) ID: %#x %#x",
		      host->cmd_op.cs, id[0], id[1]);
	if (ret < 0)
		return NULL;
	len = ret;
	for (; spi_dev->id_len; spi_dev++) {
		if (memcmp(id, spi_dev->id, spi_dev->id_len))
			continue;
		/* element with an even number of arrays, so increase is 2 */
		for (ix = 2; ix < spi_dev->id_len; ix++) {
			ret = sprintf_s(buffer + len, TMP_BUF_LEN - len, " %#x", id[ix]);
			if (ret < 0)
				return NULL;
			len += ret;
		}
		printf("%s Name:\"%s\"\n", buffer, spi_dev->name);

		fmc_pr(BT_DBG, "\t||-CS(%d) found SPI Nand: %s\n",
		       host->cmd_op.cs, spi_dev->name);

		type->name = spi_dev->name;
		if (memcpy_s(type->id, NAND_MAX_ID_LEN, spi_dev->id, spi_dev->id_len))
			printf("ERR:%s %d\n", __func__, __LINE__);
		type->pagesize = spi_dev->pagesize;
		type->chipsize = byte_to_mb(spi_dev->chipsize);
		type->erasesize = spi_dev->erasesize;
		type->id_len = spi_dev->id_len;
		type->oobsize = spi_dev->oobsize;
		type->options = chip->options;
		fmc_pr(BT_DBG, "\t|-Save struct spi_nand_info info\n");

		mtd->size = spi_dev->chipsize;

		fmc100_spi_ids_probe(host, spi_dev);

		fmc_pr(BT_DBG, "\t*-Found SPI nand: %s\n", spi_dev->name);

		return type;
	}

	fmc_pr(BT_DBG, "\t*-Not found SPI nand flash, ID: %s\n", buffer);

	return NULL;
}

void fmc_spi_nand_ids_register(void)
{
#ifndef CONFIG_SYS_NAND_QUIET_TEST
	printf("SPI Nand ID Table Version %s\n", SPI_NAND_ID_TAB_VER);
#endif
	get_flash_type = spi_nand_get_flash_info;
}
