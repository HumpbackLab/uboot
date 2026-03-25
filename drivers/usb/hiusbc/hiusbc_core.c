/*
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2020-2024. All rights reserved.
 */

#include <linux/delay.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <dm/devres.h>

#include "hiusbc_core.h"
#include "hiusbc_debug.h"
#include "hiusbc_gadget.h"
#include "hiusbc_event.h"
#include "asm/arch-hi3511cv100/platform.h"

static void hiusbc_set_vbus_quirk(struct hiusbc *hiusbc)
{
	u32 reg;
	hiusbc_dbg(HIUSBC_DEBUG_ERR, "hiusbc->set_vbus_quirk %d\n", hiusbc->set_vbus_quirk);

	if (hiusbc->set_vbus_quirk) {
		reg = hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_U2_VBUS_SEL_OFFSET);
		reg |= hiusbc_u2_vbus_sel(HIUSBC_U2_VBUS_FORCE);
		hiusbc_writel(reg, hiusbc->com_regs, MPI_APP_COM_REG_U2_VBUS_SEL_OFFSET);

		reg = hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_U2_VBUS_FCE_EN_OFFSET);
		reg |= MPI_APP_COM_REG_U2_VBUS_FCE_EN_MASK;
		hiusbc_writel(reg, hiusbc->com_regs, MPI_APP_COM_REG_U2_VBUS_FCE_EN_OFFSET);
	}

	/* enable u2 vbus filter and set window to 10ms */
	reg = hiusbc_readl(hiusbc->dev_regs, MPI_APP_DEVICE_REG_DEV_U2VBUS_FILTER_OFFSET);
	reg &= ~(MPI_APP_DEVICE_REG_U2_VBUS_FILTER_BYASS_MASK << MPI_APP_DEVICE_REG_U2_VBUS_FILTER_BYASS_SHIFT);
	reg &= ~(MPI_APP_DEVICE_REG_U2_VBUS_DET_WINDOW_MASK << MPI_APP_DEVICE_REG_U2_VBUS_DET_WINDOW_SHIFT);
	reg |= (MPI_APP_DEVICE_REG_U2_VBUS_DET_WINDOW_RESETVAL << MPI_APP_DEVICE_REG_U2_VBUS_DET_WINDOW_SHIFT);
	hiusbc_writel(reg, hiusbc->dev_regs, MPI_APP_DEVICE_REG_DEV_U2VBUS_FILTER_OFFSET);
}

static bool hiusbc_is_u2_only(struct hiusbc *hiusbc)
{
#if 0
	int ret;
	u32 portid;
	struct device *parent = hiusbc->dev->parent;

	if (parent == NULL)
		return false;

	ret = device_property_read_u32(parent, "portid", &portid);
	if (ret != 0) {
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "get portid failed\n");
		return false;
	}
	hiusbc_dbg(HIUSBC_DEBUG_ERR, "%s:portid %d\n", __func__, portid);
	// return hiusb_check_is_u2_only_by_portid(portid);
#else
	return true;
#endif

}

static int hiusbc_init_phy(struct hiusbc *hiusbc)
{
	u32 reg;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	if (hiusbc->max_speed < USB_SPEED_SUPER || hiusbc_is_u2_only(hiusbc)) {
		/* turn on U2 phy only. */
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "turn on U2 phy only\n");
		reg = hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_PHY_SEL_MODE_OFFSET);
		reg &= ~MPI_APP_COM_REG_PHY_SEL_MODE_MASK;
		reg |= hiusbc_phy_set(HIUSBC_PHY_SET_U2_ONLY);
		hiusbc_writel(reg, hiusbc->com_regs, MPI_APP_COM_REG_PHY_SEL_MODE_OFFSET);

		reg = hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_U3_CONTINUE_MODE_OFFSET);
		reg |= MPI_APP_COM_REG_USBC_U2_EN_MASK;
		hiusbc_writel(reg, hiusbc->com_regs, MPI_APP_COM_REG_U3_CONTINUE_MODE_OFFSET);
	}

	if (hiusbc->is_fpga == 0)
		return 0;

	hiusbc_dbg(HIUSBC_DEBUG_ERR, "Force phy don't go to low power\n");
	// Force phy don't go to low power. Because FPGA can't switch clk.
	// 0x28838 = 0
	hiusbc_writel(0, hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_HST_U2_U3_PHY_LP_EN_OFFSET);
	// 0x28860 = 0
	hiusbc_writel(0, hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_HST_POWERED_OFF_PHY_LP_EN_OFFSET);
	// 0x28a04 = 0
	hiusbc_writel(0, hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_DEV_LP_CFG_OFFSET);

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "-\n");

	return 0;
}

static void hiusbc_init_clk(struct hiusbc *hiusbc)
{
	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	if (hiusbc->clk_delta_pn != 0) {
		hiusbc_writel(hiusbc->clk_delta_pn, hiusbc->com_regs, MPI_APP_COM_REG_DELTA_CFG_PN_OFFSET);
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "set hiusbc clk_delta_pn %u\n", hiusbc->clk_delta_pn);
	}

	if (hiusbc->clk_delta_cn != 0) {
		hiusbc_writel(hiusbc->clk_delta_cn, hiusbc->com_regs, MPI_APP_COM_REG_DELTA_CFG_CN_OFFSET);
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "set hiusbc clk_delta_cn %u\n", hiusbc->clk_delta_cn);
	}

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "-\n");
}

int hiusbc_get_irq(struct hiusbc *hiusbc)
{
	// struct platform_device *hiusbc_pdev = to_platform_device(hiusbc->dev);
	int irq;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");
	// irq = platform_get_irq(hiusbc_pdev, 0);
	irq = 72;
	if (irq > 0)
		goto out;

	if (irq != -EPROBE_DEFER)
		hiusbc_dbg(HIUSBC_DEBUG_SYS, "missing irq\n");

	if (irq == 0)
		irq = -EINVAL;

out:
	hiusbc_dbg(HIUSBC_DEBUG_SYS, "- irq = %d\n", irq);
	return irq;
}

int hiusbc_reset_controller(struct hiusbc *hiusbc)
{
	u32 reg;
	u32 drd_mode_backup;
	u32 timeout = 1000000;
	int ret = 0;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	if (hiusbc->is_fpga) {
		hiusbc_writel(0xff, hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_ULPI_REG_RW_TIMEOUT_V_OFFSET);
		reg = hiusbc_readl(hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_ULPI_REG_RW_TIMEOUT_V_OFFSET);
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "tx cmd timeout 0x%x  0x%x\n",
			   MPI_U2_PM_UIU_REG_CSR_ULPI_REG_RW_TIMEOUT_V_OFFSET, reg);
	}

	/* we need to switch to device mode before dev_rst. */
	drd_mode_backup = hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_DRD_MODE_OFFSET);
	if (hiusbc_get_drd_mode(drd_mode_backup) == HIUSBC_DRD_MODE_HOST)
		hiusbc_writel(hiusbc_drd_mode(HIUSBC_DRD_MODE_DEVICE), hiusbc->com_regs,
			      MPI_APP_COM_REG_DRD_MODE_OFFSET);

	udelay(100);
	reg = hiusbc_readl(hiusbc->dev_regs, MPI_APP_DEVICE_REG_DEV_RST_OFFSET);
	reg |= MPI_APP_DEVICE_REG_DEV_RST_MASK;
	hiusbc_writel(reg, hiusbc->dev_regs, MPI_APP_DEVICE_REG_DEV_RST_OFFSET);
	udelay(200);

	do {
		reg = hiusbc_readl(hiusbc->dev_regs, MPI_APP_DEVICE_REG_DEV_RST_OFFSET);
		reg &= MPI_APP_DEVICE_REG_DEV_RST_MASK;
		udelay(1);
	} while (reg && --timeout);

	if (reg != 0 && timeout == 0) {
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "phy done status 0x%x\n",
			   hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_PHY_DONE_STATUS_OFFSET));
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "Timeout to reset controller!\n");
		ret = -ETIMEDOUT;
	}

	if (hiusbc_get_drd_mode(drd_mode_backup) == HIUSBC_DRD_MODE_HOST)
		hiusbc_writel(drd_mode_backup, hiusbc->com_regs, MPI_APP_COM_REG_DRD_MODE_OFFSET);

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "-\n");

	return ret;
}

void hiusbc_set_speed(struct hiusbc *hiusbc, enum usb_device_speed speed)
{
	bool u3_en = true;
	bool hs_en = true;
	bool ssp_en = true;
	u32 reg;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+ speed = %d\n", speed);

	switch (speed) {
	case USB_SPEED_LOW:
	case USB_SPEED_FULL:
		hs_en = false;
		/* fall-throung */ /* FALLTHRU */
	case USB_SPEED_HIGH:
		u3_en = false;
		break;

	case USB_SPEED_SUPER:
		ssp_en = false;
		break;
	case USB_SPEED_SUPER_PLUS:
		/* fall-through */
		break;

	default:
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "invalid speed = %d.\n", speed);
	}

	reg = hiusbc_readl(hiusbc->com_regs, MPI_APP_COM_REG_U3_CONTINUE_MODE_OFFSET);
	if (u3_en)
		reg |= MPI_APP_COM_REG_USBC_U3_EN_MASK;
	else
		reg &= ~MPI_APP_COM_REG_USBC_U3_EN_MASK;
	hiusbc_writel(reg, hiusbc->com_regs, MPI_APP_COM_REG_U3_CONTINUE_MODE_OFFSET);

	reg = hiusbc_readl(hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_DEV_PRTRST_HS_HANDSHAKE_EN_OFFSET);
	if (hs_en)
		reg |= MPI_U2_PM_UIU_REG_CSR_DEV_PRTRST_HS_HANDSHAKE_EN_MASK;
	else
		reg &= ~MPI_U2_PM_UIU_REG_CSR_DEV_PRTRST_HS_HANDSHAKE_EN_MASK;
	hiusbc_writel(reg, hiusbc->u2_piu_regs, MPI_U2_PM_UIU_REG_CSR_DEV_PRTRST_HS_HANDSHAKE_EN_OFFSET);

	reg = hiusbc_readl(hiusbc->u3_link_regs, MPI_U3_LINK_REG_CSR_TARGET_SPEED_OFFSET);
	reg &= ~MPI_U3_LINK_REG_CSR_TARGET_SPEED_MASK;
	if (ssp_en)
		reg |= (1 << MPI_U3_LINK_REG_CSR_TARGET_SPEED_SHIFT);
	hiusbc_writel(reg, hiusbc->u3_link_regs, MPI_U3_LINK_REG_CSR_TARGET_SPEED_OFFSET);

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "-\n");
}

static int hiusbc_init_dr_mode(struct hiusbc *hiusbc)
{
	int ret = 0;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	hiusbc->current_dr_mode = HIUSBC_DR_MODE_UNKNOWN;

	switch (hiusbc->support_dr_mode) {
	case HIUSBC_DR_MODE_HOST:
	case HIUSBC_DR_MODE_DEVICE:
		hiusbc_set_mode(hiusbc, hiusbc->support_dr_mode);
		break;

	case HIUSBC_DR_MODE_BOTH:
		// ret = hiusbc_drd_init(hiusbc);
		break;

	default:
		ret = -EINVAL;
		break;
	}
	return ret;
}

static void hiusbc_exit_current_mode(struct hiusbc *hiusbc)
{
	unsigned long flags;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	switch (hiusbc->current_dr_mode) {
	case HIUSBC_DR_MODE_DEVICE:
		hiusbc_gadget_exit(hiusbc);
		break;
	case HIUSBC_DR_MODE_HOST:
		// hiusbc_host_exit(hiusbc);
		break;
	default:
		break;
	}

	spin_lock_irqsave(&hiusbc->lock, flags);
	hiusbc->current_dr_mode = HIUSBC_DR_MODE_UNKNOWN;
	spin_unlock_irqrestore(&hiusbc->lock, flags);
}

static void hiusbc_set_txdeemph(struct hiusbc *hiusbc)
{
	u32 reg;
	u8 lane;

	if (!hiusbc->combophy_regs || hiusbc->gen2_txdeemph_reg == 0 || hiusbc->max_speed < USB_SPEED_SUPER)
		return;

	reg = readl(hiusbc->combophy_regs + HIUSBC_U3PHY_MODE);
	lane = (reg & BIT(3)) != 0 ? 1 : 0;
	pr_err("combophy phy mode reg 0x%x lane 0x%x\n", reg, lane);

	reg = readl(hiusbc->combophy_regs + hiusbc->gen2_txdeemph_reg);
	reg &= BIT(8);
	pr_err("ffe v48 0x%x\n", reg);
	if (reg) {
		if (lane == 0)
			writel(HIUSBC_U3PHY_FFE_V48_LANE0, u3_phy_ffe_sig_reg(hiusbc->combophy_regs, lane));
		else
			writel(HIUSBC_U3PHY_FFE_V48_LANE1, u3_phy_ffe_sig_reg(hiusbc->combophy_regs, lane));

		writel(HIUSBC_U3PHY_FFE_V48, u3_phy_txdeemphctrl(hiusbc->combophy_regs, lane));
		hiusbc_writel(hiusbc->gen2_txdeemph_v48_cp15, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH0_OFFSET);
		hiusbc_writel(hiusbc->gen2_txdeemph_v48_cp13, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH1_OFFSET);
		hiusbc_writel(hiusbc->gen2_txdeemph_v48_cp14, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH2_OFFSET);
		hiusbc_writel(hiusbc->gen2_txdeemph_v48_cp16, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH3_OFFSET);
	} else {
		if (lane == 0)
			writel(HIUSBC_U3PHY_FFE_V36_LANE0, u3_phy_ffe_sig_reg(hiusbc->combophy_regs, lane));
		else
			writel(HIUSBC_U3PHY_FFE_V36_LANE1, u3_phy_ffe_sig_reg(hiusbc->combophy_regs, lane));

		writel(HIUSBC_U3PHY_FFE_V36, u3_phy_txdeemphctrl(hiusbc->combophy_regs, lane));
		hiusbc_writel(hiusbc->gen2_txdeemph_v36_cp15, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH0_OFFSET);
		hiusbc_writel(hiusbc->gen2_txdeemph_v36_cp13, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH1_OFFSET);
		hiusbc_writel(hiusbc->gen2_txdeemph_v36_cp14, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH2_OFFSET);
		hiusbc_writel(hiusbc->gen2_txdeemph_v36_cp16, hiusbc->u3_link_regs,
			      MPI_U3_LINK_REG_G2_TXDEEEMPH3_OFFSET);
	}
}

static void hiusbc_config_ssp(struct hiusbc *hiusbc)
{
	if (hiusbc->max_speed < USB_SPEED_SUPER_PLUS)
		return;

	hiusbc_dbg(HIUSBC_DEBUG_TEMP, "config hiusbc for super speed plus!\n");
	hiusbc_writel(HIUSBC_GEN2_SPEED, hiusbc->u3_link_regs, MPI_U3_LINK_REG_CSR_TARGET_SPEED_OFFSET);
	hiusbc_writel(HIUSBC_SCD_LOGIC0_SPACE, hiusbc->u3_link_regs,
		      MPI_U3_LINK_REG_CSR_SCD_LOGIC0_SPACE_LENGTH_OFFSET);
	hiusbc_writel(HIUSBC_SCD_LOGIC1_SPACE, hiusbc->u3_link_regs,
		      MPI_U3_LINK_REG_CSR_SCD_LOGIC1_SPACE_LENGTH_OFFSET);
	hiusbc_writel(HIUSBC_CSR_RXEQ_GEN, hiusbc->u3_link_regs, MPI_U3_LINK_REG_CSR_PL_2_RXEQ_GEN_OFFSET);
	hiusbc_writel(HIUSBC_CSR_REPEAT_MIN, hiusbc->u3_link_regs, MPI_U3_LINK_REG_CSR_SCD_LOGIC1_REPEAT_MIN_OFFSET);
}

static void hiusbc_enter_desired_mode(struct hiusbc *hiusbc)
{
	unsigned long flags;
	int ret = 0;
	u32 reg;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	spin_lock_irqsave(&hiusbc->lock, flags);
	hiusbc->current_dr_mode = hiusbc->desired_dr_mode;
	spin_unlock_irqrestore(&hiusbc->lock, flags);

	hiusbc_init_phy(hiusbc);
	hiusbc_init_clk(hiusbc);
	hiusbc_set_vbus_quirk(hiusbc);
	hiusbc_set_txdeemph(hiusbc);
	hiusbc_config_ssp(hiusbc);

	switch (hiusbc->desired_dr_mode) {
	case HIUSBC_DR_MODE_DEVICE:
		ret = hiusbc_run_stop(hiusbc, 0);
		if (ret) {
			hiusbc_dbg(HIUSBC_DEBUG_ERR, "failed to stop controller!\n");
			break;
		}

		/* switch clk */
		reg = hiusbc_readl(hiusbc->hub_regs, USBC_HUB_REG_USBC_SOFT_RST_OFFSET);
		reg |= (1 << USBC_HUB_REG_RST_SOFT_TRPU_DEV_N_SHIFT);
		hiusbc_writel(reg, hiusbc->hub_regs, USBC_HUB_REG_USBC_SOFT_RST_OFFSET);

		ret = hiusbc_reset_controller(hiusbc);
		if (ret) {
			hiusbc_dbg(HIUSBC_DEBUG_ERR, "failed to reset controlle!\n");
			break;
		}

		hiusbc_writel(hiusbc_drd_mode(HIUSBC_DRD_MODE_DEVICE), hiusbc->com_regs,
			      MPI_APP_COM_REG_DRD_MODE_OFFSET);

		reg = hiusbc_readl(hiusbc->hub_regs, USBC_HUB_REG_USBC_SOFT_RST_OFFSET);
		reg &= ~USBC_HUB_REG_RST_SOFT_TRPU_HOST_N_MASK;
		hiusbc_writel(reg, hiusbc->hub_regs, USBC_HUB_REG_USBC_SOFT_RST_OFFSET);

		ret = hiusbc_gadget_init(hiusbc);
		if (ret)
			hiusbc_dbg(HIUSBC_DEBUG_ERR, "failed to init device mode!\n");
		break;
	case HIUSBC_DR_MODE_HOST:
		ret = -1;
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "failed to init host mode!\n");
		break;
	default:
		break;
	}

	if (ret) {
		spin_lock_irqsave(&hiusbc->lock, flags);
		hiusbc->current_dr_mode = HIUSBC_DR_MODE_UNKNOWN;
		spin_unlock_irqrestore(&hiusbc->lock, flags);
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "Set current_dr_mode to _UNKNOWN!\n");
	}
}

static void hiusbc_exit_dr_mode(struct hiusbc *hiusbc)
{
	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	switch (hiusbc->support_dr_mode) {
		case HIUSBC_DR_MODE_HOST:
		case HIUSBC_DR_MODE_DEVICE:
			hiusbc_exit_current_mode(hiusbc);
			break;
		default:
			break;
	}
}

void hiusbc_set_mode(struct hiusbc *hiusbc, enum hiusbc_dr_mode desired_mode)
{
	enum hiusbc_dr_mode current_mode = hiusbc->current_dr_mode;
	unsigned long flags;

	hiusbc_dbg(HIUSBC_DEBUG_ERR, "current_mode = %d, desired_mode = %d\n", current_mode, desired_mode);

	if (desired_mode == current_mode || desired_mode == HIUSBC_DR_MODE_BOTH)
		return;

	spin_lock_irqsave(&hiusbc->lock, flags);
	hiusbc->desired_dr_mode = desired_mode;
	spin_unlock_irqrestore(&hiusbc->lock, flags);

	hiusbc_exit_current_mode(hiusbc);

	hiusbc_enter_desired_mode(hiusbc);

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "-\n");
}

static void hiusbc_get_properties(struct hiusbc *hiusbc)
{
	struct device *dev = hiusbc->dev;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	hiusbc->support_dr_mode = HIUSBC_DR_MODE_DEVICE;

	hiusbc->sysdev = dev;

	hiusbc->set_vbus_quirk = 0;

	hiusbc->is_fpga = 0;

	hiusbc->host_abort_cmd_quirk = 0;

	hiusbc->host_ca_timeout_quirk = 0;

	hiusbc->clk_delta_pn = 0;

	hiusbc->clk_delta_cn = 0;

	hiusbc->sg_supported = 0;

	hiusbc->max_speed = USB_SPEED_HIGH;

	hiusbc->hird_suspend = 12;

	hiusbc->usb2_dev_lpm_capable = 0;
	hiusbc->usb3_dev_lpm_capable = 0;
	hiusbc->usb3_dev_lpm_u1_accept = 1;
	hiusbc->usb3_dev_lpm_u2_accept = 1;
	hiusbc->usb3_dev_lpm_u1_initiate = 1;
	hiusbc->usb3_dev_lpm_u2_initiate = 1;
	hiusbc->usb3_dev_lpm_ux_exit = 0;
	hiusbc->dis_gadget_u2_lpm_bulk_always_idle = 0;

	hiusbc->usb3_host_lpm_capable = 0;
	hiusbc->usb2_host_lpm_capable = 0;

#ifdef CONFIG_HIUSBC_EDA_TEST_CASE
	hiusbc->force_maxp = 1;
#endif
}

static int hiusbc_init_regs(struct hiusbc *hiusbc, struct resource *res)
{
	void __iomem *regs = (void*)USB3_CTRL_REG_BASE;
	int ret = 0;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	hiusbc->regs = regs;

	hiusbc->host_regs = regs + MPI_APP_HOST_REG_BASE_ADDR;
	hiusbc->dev_regs = regs + MPI_APP_DEVICE_REG_BASE_ADDR;
	hiusbc->com_regs = regs + MPI_APP_COM_REG_BASE_ADDR;
	hiusbc->hub_regs = regs + USBC_HUB_REG_BASE_ADDR;

	hiusbc->lmi_regs = regs + MPI_MAU_LMI_REG_BASE_ADDR;

	hiusbc->u2_pl_regs = regs + MPI_U2_PL_REG_BASE_ADDR;
	hiusbc->u2_piu_regs = regs + MPI_U2_PM_UIU_REG_BASE_ADDR;
	hiusbc->u3_pl_regs = regs + MPI_U3PL_REG_BASE_ADDR;
	hiusbc->u3_link_regs = regs + MPI_U3_LINK_REG_BASE_ADDR;

	hiusbc_dbg(HIUSBC_DEBUG_ERR, "base add = 0x%pK, dev_regs = 0x%pK, u3_link_regs = 0x%pK\n", regs,
		   hiusbc->dev_regs, hiusbc->u3_link_regs);

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "-\n");

	return ret;
}

static void hiusbc_clear_regs(struct hiusbc *hiusbc, struct resource *res)
{
	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	hiusbc->regs = NULL;
	hiusbc->regs_size = 0;

	hiusbc->host_regs = NULL;
	hiusbc->dev_regs = NULL;
	hiusbc->com_regs = NULL;
	hiusbc->hub_regs = NULL;
	hiusbc->lmi_regs = NULL;
	hiusbc->u2_pl_regs = NULL;
	hiusbc->u2_piu_regs = NULL;
	hiusbc->u3_pl_regs = NULL;
	hiusbc->u3_link_regs = NULL;
}

struct hiusbc *g_hiusbc;
static int hiusbc_probe(void *dev)
{
	struct resource *res = NULL;
	struct hiusbc *hiusbc = NULL;
	int ret;

	hiusbc_dbg(HIUSBC_DEBUG_ERR, "+\n");
	hiusbc = devm_kzalloc(dev, sizeof(*hiusbc), GFP_KERNEL);
	if (!hiusbc) {
		ret = -ENOMEM;
		goto exit;
	}

	g_hiusbc = hiusbc;
	hiusbc->dev = dev;	
	dev_set_drvdata(dev, hiusbc);

	ret = hiusbc_init_regs(hiusbc, res);
	if (ret) {
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "Failed to initial registers of hiusbc.\n");
		goto exit;
	}

	hiusbc_get_properties(hiusbc);

	spin_lock_init(&hiusbc->lock);

	ret = hiusbc_init_dr_mode(hiusbc);
	if (ret) {
		hiusbc_dbg(HIUSBC_DEBUG_ERR, "Failed to initial dr mode of hiusbc.\n");
		goto dr_mode_err;
	}

	hiusbc_dbg(HIUSBC_DEBUG_ERR, "-\n");
	return 0;

dr_mode_err:
	hiusbc_clear_regs(hiusbc, res);

exit:
	hiusbc_dbg(HIUSBC_DEBUG_ERR, "-: ret = %d\n", ret);
	return ret;
}

static int hiusbc_remove(void *dev)
{
	struct hiusbc *hiusbc = g_hiusbc;

	hiusbc_dbg(HIUSBC_DEBUG_SYS, "+\n");

	hiusbc_exit_dr_mode(hiusbc);

	hiusbc_clear_regs(hiusbc, NULL);

	return 0;
}

int board_usb_init(int index, enum usb_init_type init)
{
	printf("###ownn hiusbc board_usb_init index:%d usb_init_type:%d\n", index, init);
	index = 0;
	init = USB_INIT_DEVICE;
	if (index == 0 && init == USB_INIT_DEVICE)
		return hiusbc_probe(NULL);
	return -EINVAL;
}

int board_usb_cleanup(int index, enum usb_init_type init)
{
	return hiusbc_remove(NULL);
}

int usb_gadget_handle_interrupts(int index)
{
	if (g_hiusbc == NULL)
		printf("###ownn g_hiusbc is NULL\n");
	hiusbc_interrupt(0, g_hiusbc);
	return 0;
}

