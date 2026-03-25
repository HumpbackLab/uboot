#
# The Flash Memory Controller v100 Device Driver for vendor
#
# Copyright (c) 2016 HiSilicon (Shanghai) Technologies Co., Ltd.
#
# This program is free software; you can redistribute  it and/or modify it
# under  the terms of  the GNU General  Public License as published by the
# Free Software Foundation;  either version 2 of the  License, or (at your
# option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <http://www.gnu.org/licenses/>.
#
#

export OSDRV_DIR=$(shell pwd)

ifeq ($(OSDRV_DIR)/drivers/mtd/nand/raw/fmc100/fmc_ids, $(wildcard $(OSDRV_DIR)/drivers/mtd/nand/raw/fmc100/fmc_ids))
FMC_IDS=fmc_ids
else
FMC_IDS=
endif

obj-y += fmc100.o fmc100_os.o fmc_spi_nand_ids.o fmc100_spi_general.o
obj-$(CONFIG_TARGET_HI3516CV610) += $(FMC_IDS)/fmc_ids_hi3516cv610.o
obj-$(CONFIG_TARGET_HI3516CV608) += $(FMC_IDS)/fmc_ids_hi3516cv610.o
obj-$(CONFIG_TARGET_HI3519DV500) += $(FMC_IDS)/fmc_ids_hi3519dv500.o
obj-$(CONFIG_TARGET_HI3516DV500) += $(FMC_IDS)/fmc_ids_hi3519dv500.o
obj-$(CONFIG_TARGET_HI3511CV100) += $(FMC_IDS)/fmc_ids_hi3511cv100.o
