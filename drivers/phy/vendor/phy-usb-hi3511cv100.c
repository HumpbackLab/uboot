/*
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2020-2025. All rights reserved.
 */
#include <asm/arch-hi3511cv100/platform.h>
#include <dm.h>
#include <usb.h>
#include <usb/xhci.h>
#include <linux/delay.h>
#include "phy-usb.h"

/* USB CRG register */
#define REG_BASE_CRG					0x11010000

/* VBUS IO register */
#define VBUS_IO_REG					0x10260024
#define VBUS_IO_ENABLE_VAL				0x1101
#define VBUS_IO_DEFAULT_VAL				0x1100
#define OTP_VBUS_MASK					(0x1 << 6)

/* USB PHY base register */
#define USB2_PHY0_BASE_ADDR				0x10310000
#define USB2_PHY0_ANA_CFG0_ADDR_OFFSET			0x0
#define USB2_PHY0_ANA_CFG2_ADDR_OFFSET			0x8
#define USB2_PHY0_ANA_CFG3_ADDR_OFFSET			0xC
#define USB2_PHY0_ANA_CFG4_ADDR_OFFSET			0x10
#define USB2_PHY0_ANA_CFG5_ADDR_OFFSET			0x14

#define USB2_PHY0_RG_TEST_ATOP_BIT31_OFFSET		31

#define USB2_0_PHY_PLLCK_MASK				0x3
#define USB2_0_PHY_PLLCK_VAL				0x3

#define USB2_PHY_RG_HSTX_DEEN_ADDR_OFFSET	0x0
#define USB2_PHY_RG_HSTX_DEEN_OFFSET	5
#define USB2_PHY_RG_HSTX_DEEN_MASK	0x1
#define USB2_PHY_RG_HSTX_DEEN_VAL	0x1
 
#define USB2_PHY_RG_HSTX_DE_ADDR_OFFSET	0x0
#define USB2_PHY_RG_HSTX_DE_OFFSET	8
#define USB2_PHY_RG_HSTX_DE_MASK	0xF
#define USB2_PHY_RG_HSTX_DE_VAL	0x4
 
#define USB2_PHY_RG_PLL_ICP_CTRL_ADDR_OFFSET	0x4
#define USB2_PHY_RG_PLL_ICP_CTRL_OFFSET	24
#define USB2_PHY_RG_PLL_ICP_CTRL_MASK	0xF
#define USB2_PHY_RG_PLL_ICP_CTRL_VAL	0xA
 
#define USB2_PHY_RG_VDISCREF_SEL_ADDR_OFFSET	0x8
#define USB2_PHY_RG_VDISCREF_SEL_OFFSET	16
#define USB2_PHY_RG_VDISCREF_SEL_MASK	0x7
#define USB2_PHY_RG_VDISCREF_SEL_VAL	0x4
 
#define USB2_PHY_RE_TEST_TX_ADDR_OFFSET	0x8
#define USB2_PHY_RE_TEST_TX_OFFSET	21
#define USB2_PHY_RE_TEST_TX_MASK	0x1
#define USB2_PHY_RE_TEST_TX_VAL	0x1
 
#define USB2_PHY_RG_TEST_ATOP_ADDR_OFFSET	0xC
#define USB2_PHY_RG_TEST_ATOP_OFFSET	31
#define USB2_PHY_RG_TEST_ATOP_MASK	0x1
#define USB2_PHY_RG_TEST_ATOP_VAL	0x1
 
#define USB2_PHY_RG_ANA_RESV_ADDR_OFFSET	0x408
#define USB2_PHY_RG_ANA_RESV_OFFSET	0
#define USB2_PHY_RG_ANA_RESV_MASK	0x7
#define USB2_PHY_RG_ANA_RESV_VAL	0x7

/* USB CRG register */
#define USB2_PHY0_CRG_OFFSET				0x38c0
#define USB2_PHY0_CRG_DEFAULT_VAL			0x00000005
#define USB2_PHY0_CRG_REF_PLL_CKEN			(0x1 << 5)
#define USB2_PHY0_CRG_REF_XTAL_CKEN			(0x1 << 4)
#define USB2_PHY0_CRG_APB_RST_REQ			(0x1 << 2)
#define USB2_PHY0_CRG_RST_REQ				(0x1 << 0)

#define USB3_CTRL0_CRG_OFFSET				0x3940
#define USB3_CTRL0_CRG_DEFAULT_VAL			0x0000000D
#define USB3_CTRL0_UTMI_CKEN				(0x1 << 10)
#define USB3_CTRL0_BUS_CKEN				(0x1 << 8)
#define USB3_CTRL0_SYS_CKEN				(0x1 << 6)
#define USB3_CTRL0_REF_CKEN				(0x1 << 5)
#define USB3_CTRL0_SUSPEND_CKEN				(0x1 << 4)
#define USB3_CTRL0_RAS_SRST_REQ				(0x1 << 1)
#define USB3_CTRL0_SYS_SRST_REQ				(0x1 << 0)

/* OTP */
#define OTP_USB_VENDOR_ID_ADDR				(OTP_SHADOW_BASE + 0x0020)
#define OTP_USB_VENDOR_ID_MASK				0xFFFF

#define OTP_USB2_PHY0_TRIM				(OTP_SHADOW_BASE + 0x12C)
#define OTP_USB2_PHY0_EXCEPT_RES_TRIM_SEL_MASK		(0x1 << 30)
#define OTP_USB2_PHY0_EXCEPT_RES_TRIM_SEL_OFFSET	30
#define OTP_USB2_PHY0_RG_TEST_ATOP_BIT31_SEL_MASK	(0x1 << 31)
#define OTP_USB2_PHY0_RG_TEST_ATOP_BIT31_OFFSET		31

#define REG_AHB_MISC_BASE				0x10270000

/* MISC phy0 trim */
#define MISC_USB2_PHY0_TRIM1_REG_OFFSET			(REG_AHB_MISC_BASE + 0x34C)
#define MISC_USB2_PHY0_TRIM_SEL_FROM_TOP_OFFSET		20

#define MPI_APP_COM_REG_PHY_SEL_MODE_OFFSET   0x628
#define MPI_APP_COM_REG_PHY_SEL_MODE_MASK     0x3
#define MPI_APP_COM_REG_PHY_SEL_MODE_SHIFT    0
#define MPI_APP_COM_REG_BASE_ADDR 0x10000
#define PHY_SET_U2_ONLY 0

#define USB_PORT_BASE_ADDR 0x010260000
/* USB0_PWREN, V11 */
#define USB0_PWREN_OFFSET 0x28
#define USB0_PWREN_VAL 0x1101
/* USB0_VBUS, Y11 */
#define USB0_VBUS_OFFSET 0x24
#define USB0_VBUS_VAL 0x1001
/* USB0_OVRCUR, W11 */
#define USB0_OVRCUR_OFFSET 0x2C
#define USB0_OVRCUR_VAL 0x1101

uint16_t get_usb_vendor_id(void)
{
	uint32_t reg_val;

	reg_val = readl(OTP_USB_VENDOR_ID_ADDR);
	reg_val &= OTP_USB_VENDOR_ID_MASK;

	return (uint16_t)reg_val;
}

static void usb_vbus_on(void)
{
	uint32_t reg_val;

	reg_val = readl(OTP_BIT_ALIGNED_LOCKABLE);
	if ((reg_val & OTP_VBUS_MASK) == 0x0) {
		/* VBUS using SoC input */
		writel(VBUS_IO_ENABLE_VAL, VBUS_IO_REG);
	}
}

int xhci_hcd_init(int index, struct xhci_hccr **ret_hccr, struct xhci_hcor **ret_hcor)
{
	if (index != 0)
		return -1;

	*ret_hccr = (struct xhci_hccr *)(USB3_CTRL_REG_BASE);
	*ret_hcor = (struct xhci_hcor *)((long) *ret_hccr
			+ HC_LENGTH(xhci_readl(&(*ret_hccr)->cr_capbase)));

	/* phy_sel_mode set to U2 only, [1:0] set 2'b00 */
	unsigned int reg;
	reg = readl(USB3_CTRL_REG_BASE + MPI_APP_COM_REG_BASE_ADDR + MPI_APP_COM_REG_PHY_SEL_MODE_OFFSET);
	reg &= ~MPI_APP_COM_REG_PHY_SEL_MODE_MASK;
	reg |= (PHY_SET_U2_ONLY << MPI_APP_COM_REG_PHY_SEL_MODE_SHIFT) & MPI_APP_COM_REG_PHY_SEL_MODE_MASK;
	writel(reg, USB3_CTRL_REG_BASE + MPI_APP_COM_REG_BASE_ADDR + MPI_APP_COM_REG_PHY_SEL_MODE_OFFSET);
	return 0;
}

static void usb2_phy0_config(void)
{
	unsigned int reg_val;
	unsigned int otp_val;

	/* trim setting */
	otp_val = readl(OTP_USB2_PHY0_TRIM);
	otp_val = (otp_val & OTP_USB2_PHY0_EXCEPT_RES_TRIM_SEL_MASK) >>
		  OTP_USB2_PHY0_EXCEPT_RES_TRIM_SEL_OFFSET;

	reg_val = readl(MISC_USB2_PHY0_TRIM1_REG_OFFSET);
	reg_val &= ~(0x1 << MISC_USB2_PHY0_TRIM_SEL_FROM_TOP_OFFSET);
	reg_val |= (otp_val << MISC_USB2_PHY0_TRIM_SEL_FROM_TOP_OFFSET);
	writel(reg_val, MISC_USB2_PHY0_TRIM1_REG_OFFSET);
	udelay(U_LEVEL2);
}

static void usb2_phy0_rg_test_config(void)
{
	unsigned int reg_val;
	unsigned int otp_val;

	otp_val = readl(OTP_USB2_PHY0_TRIM);
	otp_val = (otp_val & OTP_USB2_PHY0_RG_TEST_ATOP_BIT31_SEL_MASK) >>
		  OTP_USB2_PHY0_RG_TEST_ATOP_BIT31_OFFSET;

	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY0_ANA_CFG3_ADDR_OFFSET);
	reg_val &= ~(0x1 << USB2_PHY0_RG_TEST_ATOP_BIT31_OFFSET);
	reg_val |= (otp_val << USB2_PHY0_RG_TEST_ATOP_BIT31_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY0_ANA_CFG3_ADDR_OFFSET);
}

static void usb2_phy0_calibrate(void)
{
	/* Deemphasis adjustment enabled, [5] bit set to 1'b1 */
	u32 reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RG_HSTX_DEEN_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RG_HSTX_DEEN_MASK << USB2_PHY_RG_HSTX_DEEN_OFFSET);
	reg_val |= (USB2_PHY_RG_HSTX_DEEN_VAL << USB2_PHY_RG_HSTX_DEEN_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RG_HSTX_DEEN_ADDR_OFFSET);
 
	/* Deemphasis intensity optimization, [11:8] bit set to 4'b0100 */
	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RG_HSTX_DE_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RG_HSTX_DE_MASK << USB2_PHY_RG_HSTX_DE_OFFSET);
	reg_val |= (USB2_PHY_RG_HSTX_DE_VAL << USB2_PHY_RG_HSTX_DE_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RG_HSTX_DE_ADDR_OFFSET);
 
	/* rg_pll_icp_ctrl resolve HS TXPLL jitter, [27:24] bit set to 4'b1010 */
	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RG_PLL_ICP_CTRL_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RG_PLL_ICP_CTRL_MASK << USB2_PHY_RG_PLL_ICP_CTRL_OFFSET);
	reg_val |= (USB2_PHY_RG_PLL_ICP_CTRL_VAL << USB2_PHY_RG_PLL_ICP_CTRL_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RG_PLL_ICP_CTRL_ADDR_OFFSET);
 
	/* Disconnect vref optimization, [18:16] bit set to 3'b100 */
	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RG_VDISCREF_SEL_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RG_VDISCREF_SEL_MASK << USB2_PHY_RG_VDISCREF_SEL_OFFSET);
	reg_val |= (USB2_PHY_RG_VDISCREF_SEL_VAL << USB2_PHY_RG_VDISCREF_SEL_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RG_VDISCREF_SEL_ADDR_OFFSET);
 
	/* Deemphasis half-bit adjustment enable, [21] bit set to 1'b1 */
	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RE_TEST_TX_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RE_TEST_TX_MASK << USB2_PHY_RE_TEST_TX_OFFSET);
	reg_val |= (USB2_PHY_RE_TEST_TX_VAL << USB2_PHY_RE_TEST_TX_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RE_TEST_TX_ADDR_OFFSET);
 
	/* EOP width optimization, [31] bit set to 1'b1 */
	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RG_TEST_ATOP_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RG_TEST_ATOP_MASK << USB2_PHY_RG_TEST_ATOP_OFFSET);
	reg_val |= (USB2_PHY_RG_TEST_ATOP_VAL << USB2_PHY_RG_TEST_ATOP_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RG_TEST_ATOP_ADDR_OFFSET);
 
	/* HS PLL LPF optimization, [2:0] bit set to 3'b111 */
	reg_val = readl(USB2_PHY0_BASE_ADDR + USB2_PHY_RG_ANA_RESV_ADDR_OFFSET);
	reg_val &= ~(USB2_PHY_RG_ANA_RESV_MASK << USB2_PHY_RG_ANA_RESV_OFFSET);
	reg_val |= (USB2_PHY_RG_ANA_RESV_VAL << USB2_PHY_RG_ANA_RESV_OFFSET);
	writel(reg_val, USB2_PHY0_BASE_ADDR + USB2_PHY_RG_ANA_RESV_ADDR_OFFSET);

	/* port0 pin muxing */
	writel(USB0_PWREN_VAL, USB_PORT_BASE_ADDR + USB0_PWREN_OFFSET);
	writel(USB0_VBUS_VAL, USB_PORT_BASE_ADDR + USB0_VBUS_OFFSET);
	writel(USB0_OVRCUR_VAL, USB_PORT_BASE_ADDR + USB0_OVRCUR_OFFSET);
}

void phy_usb_init(int index)
{
	unsigned long flags;
	unsigned int reg_val;

	local_irq_save(flags);
	
	/* set vbus */
	usb_vbus_on();

	/* phy step1: PHY APB reset deassertion (prst_n = 1), delay 20us */
	reg_val = readl(REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);
	reg_val &= ~(USB2_PHY0_CRG_APB_RST_REQ);
	writel(reg_val, REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);
	udelay(U_LEVEL2);

	/* phy step2: Configure the proper frequency, delay 20us */
	reg_val = readl(REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);
	reg_val |= USB2_PHY0_CRG_REF_PLL_CKEN;
	reg_val |= USB2_PHY0_CRG_REF_XTAL_CKEN;
	writel(reg_val, REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);
	udelay(U_LEVEL2);

	/* phy step3: deassert the PHY POR reset */
	reg_val = readl(REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);
	reg_val &= ~(USB2_PHY0_CRG_RST_REQ);
	writel(reg_val, REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);

	/* phy step4: read efuse and set trim */
	usb2_phy0_config();

	/* phy step5: read efuse and set rg_test_atop[bit31] */
	usb2_phy0_rg_test_config();

	usb2_phy0_calibrate();
	
	udelay(U_LEVEL5);

	/* ctrl step1: Enable Clock */
	reg_val = readl(REG_BASE_CRG + USB3_CTRL0_CRG_OFFSET);
	reg_val |= USB3_CTRL0_UTMI_CKEN;
	reg_val |= USB3_CTRL0_BUS_CKEN;
	reg_val |= USB3_CTRL0_SYS_CKEN;
	reg_val |= USB3_CTRL0_REF_CKEN;
	reg_val |= USB3_CTRL0_SUSPEND_CKEN;
	writel(reg_val, REG_BASE_CRG + USB3_CTRL0_CRG_OFFSET);

	/* ctrl step2: deassert reset */
	reg_val = readl(REG_BASE_CRG + USB3_CTRL0_CRG_OFFSET);
	reg_val &= ~(USB3_CTRL0_RAS_SRST_REQ);
	reg_val &= ~(USB3_CTRL0_SYS_SRST_REQ);
	writel(reg_val, REG_BASE_CRG + USB3_CTRL0_CRG_OFFSET);
	udelay(U_LEVEL6);

	local_irq_restore(flags);
}

void xhci_hcd_stop(int index)
{
	uint32_t reg_val;

	if (index != 0)
		return;

	/* 1. write vbus io default val */
	reg_val = readl(OTP_BIT_ALIGNED_LOCKABLE);
	if ((reg_val & OTP_VBUS_MASK) == 0x0) {
		writel(VBUS_IO_DEFAULT_VAL, VBUS_IO_REG);
	}

	/* 2. write usb3 ctrl0 crg default val */
	writel(USB3_CTRL0_CRG_DEFAULT_VAL, REG_BASE_CRG + USB3_CTRL0_CRG_OFFSET);

	udelay(U_LEVEL1);

	/* 4. write usb2 phy0 crg default val */
	writel(USB2_PHY0_CRG_DEFAULT_VAL, REG_BASE_CRG + USB2_PHY0_CRG_OFFSET);
}

