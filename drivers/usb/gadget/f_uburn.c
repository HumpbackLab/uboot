/*
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2020-2024. All rights reserved.
 */


#include <common.h>
#include <command.h>
#include <console.h>
#include <env.h>
#include <log.h>
#include <part.h>
#include <linux/errno.h>
#include <linux/netdevice.h>
#include <linux/usb/ch9.h>
#include <linux/usb/cdc.h>
#include <linux/usb/gadget.h>
#include <net.h>
#include <usb.h>
#include <malloc.h>
#include <memalign.h>
#include <linux/ctype.h>
#include <securec.h>

#include "gadget_chips.h"

#define USB_BULK_BUF_SIZE 512

#define USTART 0xFA
#define UHEAD 0xFE
#define UDATA 0xDA
#define UTAIL 0xED
#define UCMD 0XAB

#define USB_BULK_OUT_EP 1
#define USB_BULK_IN_EP 1

static unsigned long rx_addr;
static unsigned int rx_length;
static unsigned int act_length;
u32 usb_state = 0;

enum uburn_protocol_state {
	UBURN_STATE_INIT = 0x0,
	UBURN_STATE_OK = 0x01,
	UBURN_STATE_ERR = 0x02,
	UBURN_STATE_DATA = 0x03,
	UBURN_STATE_FIN = 0x04,
};

struct uburn_dev {
	struct usb_gadget *gadget;
	struct usb_request *ctrl_req;
	struct usb_request *in_req, *out_req;
	struct usb_ep *in_ep, *out_ep;
	u8 config;
	u8 out_bulk_buff[USB_BULK_BUF_SIZE];
	u8 in_bulk_buff[USB_BULK_BUF_SIZE];
	struct usb_gadget_driver uburn_driver;
};
struct uburn_dev g_uburn;

#define CONFIG_VALUE 1

static struct usb_device_descriptor device_desc = {
	.bLength = USB_DT_DEVICE_SIZE,
	.bDescriptorType = USB_DT_DEVICE,

	.bcdUSB = __constant_cpu_to_le16(0x0200),

	.bDeviceClass = 0, /* per interface */
	.bDeviceSubClass = 0,
	.bDeviceProtocol = 0,

	.bMaxPacketSize0 = 64, /* changed by udc later */

	.idVendor = 0, /* changed by otp later */
	.idProduct = 0xD001,
	.bcdDevice = 0x0100,

	.iManufacturer = 0,
	.iProduct = 0,
	.iSerialNumber = 0,

	.bNumConfigurations = 1,
};

#define USB_PROTOCOL_VENDOR_SPEC 0xFF

static struct usb_interface_descriptor interface_desc = {
	.bLength = USB_DT_INTERFACE_SIZE,
	.bDescriptorType = USB_DT_INTERFACE,
	.bInterfaceNumber = 0,
	.bAlternateSetting = 0,
	.bNumEndpoints = 2,
	.bInterfaceClass = USB_CLASS_VENDOR_SPEC,
	.bInterfaceSubClass = USB_SUBCLASS_VENDOR_SPEC,
	.bInterfaceProtocol = USB_PROTOCOL_VENDOR_SPEC,
	.iInterface = 0,
};

static struct usb_endpoint_descriptor hs_bulk_in = {
	.bLength = USB_DT_ENDPOINT_SIZE,
	.bDescriptorType = USB_DT_ENDPOINT,
	.bEndpointAddress = USB_DIR_IN | USB_BULK_IN_EP,
	.bmAttributes = USB_ENDPOINT_XFER_BULK,
	.wMaxPacketSize = 0x200, /* 512 of high-speed */
	.bInterval = 0,
};

static struct usb_endpoint_descriptor hs_bulk_out = {
	.bLength = USB_DT_ENDPOINT_SIZE,
	.bDescriptorType = USB_DT_ENDPOINT,
	.bEndpointAddress = USB_DIR_OUT | USB_BULK_OUT_EP,
	.bmAttributes = USB_ENDPOINT_XFER_BULK,
	.wMaxPacketSize = 0x200, /* 512 of high-speed */
	.bInterval = 0,
};

static void uburn_setup_complete(struct usb_ep *ep, struct usb_request *req)
{
	if (req->status || req->actual != req->length)
		debug("setup complete --> %d, %d/%d\n", req->status,
		      req->actual, req->length);
}

static void uburn_unbind(struct usb_gadget *gadget)
{
	debug("%s...\n", __func__);
}

#define USB_MAX_DESC_SIZE 512

static int uburn_bind(struct usb_gadget *gadget)
{
	struct uburn_dev *pdev = &g_uburn;
	struct usb_ep *in_ep, *out_ep = NULL;
	u8 *control_req_buff = NULL;

	usb_ep_autoconfig_reset(gadget);

	in_ep = usb_ep_autoconfig(gadget, &hs_bulk_in);
	if (!in_ep) {
		pr_err("can't autoconfigure on %s\n", gadget->name);
		return -ENODEV;
	}
	/* changed to 64 by usb_ep_autoconfig, so change it back to 512 */
	hs_bulk_in.wMaxPacketSize = 512;
	in_ep->driver_data = pdev;

	out_ep = usb_ep_autoconfig(gadget, &hs_bulk_out);
	if (!out_ep) {
		pr_err("can't autoconfigure on %s\n", gadget->name);
		return -ENODEV;
	}
	/* changed to 64 by usb_ep_autoconfig, so change it back to 512 */
	hs_bulk_out.wMaxPacketSize = 512;
	out_ep->driver_data = pdev;

	if (usb_gadget_set_selfpowered(gadget)) {
		pr_err("can't set_selfpowered %s\n", gadget->name);
		return -ENODEV;
	}

	pdev->in_ep = in_ep;
	pdev->out_ep = out_ep;

	/* preallocate control message data and buffer */
	pdev->ctrl_req = usb_ep_alloc_request(gadget->ep0, GFP_KERNEL);
	if (!pdev->ctrl_req)
		goto fail;
	control_req_buff = kzalloc(USB_MAX_DESC_SIZE, GFP_KERNEL);
	if (!control_req_buff)
		goto fail;
	pdev->ctrl_req->buf = control_req_buff;
	pdev->ctrl_req->complete = uburn_setup_complete;

	pdev->gadget = gadget;
	set_gadget_data(gadget, pdev);
	gadget->ep0->driver_data = pdev;

	return 0;

fail:
	pr_err("%s failed.\n", __func__);
	uburn_unbind(gadget);
	return -1;
}

#define USB_CONFIG_VBUS_DRAW 125
uint16_t get_usb_vendor_id(void);
static int usb_do_get_descriptor(struct usb_gadget *gadget,
				 const struct usb_ctrlrequest *ctrl)
{
	struct uburn_dev *pdev = get_gadget_data(gadget);
	struct usb_request *req = pdev->ctrl_req;
	u8 *buf = req->buf;
	int value = -EOPNOTSUPP;
	u16 w_value = le16_to_cpu(ctrl->wValue);
	u16 w_length = le16_to_cpu(ctrl->wLength);
	u16 buf_remain_size = USB_MAX_DESC_SIZE;

	switch (w_value >> 8) {
	case USB_DT_DEVICE:
		device_desc.bMaxPacketSize0 = gadget->ep0->maxpacket;
		device_desc.idVendor = get_usb_vendor_id();
		value = min(w_length, (u16)device_desc.bLength);
		memcpy_s(buf, buf_remain_size, &device_desc, value);
		break;

	case USB_DT_OTHER_SPEED_CONFIG:
		/* FALLTHROUGH */
	case USB_DT_CONFIG: {
		struct usb_config_descriptor *config =
			(struct usb_config_descriptor *)buf;
		/* config desc */
		config->bLength = (uint8_t)sizeof(*config);
		config->bDescriptorType = USB_DT_CONFIG;
		config->bNumInterfaces = 1;
		config->bConfigurationValue = CONFIG_VALUE;
		config->iConfiguration = 0;
		config->bmAttributes = USB_CONFIG_ATT_ONE;
		config->bMaxPower = USB_CONFIG_VBUS_DRAW;

		buf_remain_size -= (uint16_t)sizeof(*config);
		buf += sizeof(*config);

		/* interface desc */
		(void)memcpy_s((void *)buf, buf_remain_size,
			       (void *)&interface_desc, interface_desc.bLength);
		buf_remain_size -= (uint16_t)interface_desc.bLength;
		buf += interface_desc.bLength;

		/* endpoint desc */
		(void)memcpy_s((void *)buf, buf_remain_size,
			       (void *)&hs_bulk_in, hs_bulk_in.bLength);
		buf_remain_size -= (uint16_t)hs_bulk_in.bLength;
		buf += hs_bulk_in.bLength;
		(void)memcpy_s((void *)buf, buf_remain_size,
			       (void *)&hs_bulk_out, hs_bulk_out.bLength);

		config->wTotalLength =
			(uint16_t)(sizeof(*config) + interface_desc.bLength +
				   hs_bulk_in.bLength + hs_bulk_out.bLength);
		value = config->wTotalLength;

		debug("wLength=%d, value=%d\n", w_length, value);
		value = min(w_length, (u16)value);
	} break;

	default:
		pr_err("%s value=%d error.\n", __func__, w_value);
		break;
	}

	return value;
}

static void uburn_send_complete(struct usb_ep *in_ep, struct usb_request *req)
{
	if (req == NULL) {
		pr_err("%s: error!\n", __func__);
	}
	req->actual = 0;
	req->length = 0;
}

static int uburn_send(struct uburn_dev *pdev, char *resp, int len)
{
	struct usb_request *in_req = pdev->in_req;
	int ret = 0;

	in_req->buf = pdev->in_bulk_buff;
	in_req->length = len;
	memset_s(in_req->buf, USB_BULK_BUF_SIZE, 0x0, USB_BULK_BUF_SIZE);
	memcpy_s(in_req->buf, USB_BULK_BUF_SIZE, resp, len);
	in_req->zero = 0;

	in_req->context = NULL;
	in_req->complete = uburn_send_complete;

	//printf("\n\n uburn_send\n");
	ret = usb_ep_queue(pdev->in_ep, in_req, GFP_ATOMIC);
	if (ret) {
		pr_err("%s: packet queued error!\n", __func__);
		return -1;
	}

	return 0;
}

static inline int uburn_send_str(struct uburn_dev *pdev, char *str)
{
	return uburn_send(pdev, str, strlen(str) + 1);
}

extern void usb_burn_protocol(struct usb_ep *out_ep, struct usb_request *req);

static int uburn_recv(struct uburn_dev *pdev)
{
	struct usb_request *out_req = pdev->out_req;
	int ret = 0;

	out_req->buf = pdev->out_bulk_buff;
	out_req->length = pdev->out_ep->maxpacket;
	memset_s(out_req->buf, USB_BULK_BUF_SIZE, 0x0, USB_BULK_BUF_SIZE);
	out_req->zero = 0;
	out_req->context = NULL;
	out_req->complete = usb_burn_protocol;

	//printf("\n\n uburn_recv\n");
	ret = usb_ep_queue(pdev->out_ep, out_req, GFP_ATOMIC);
	if (ret) {
		pr_err("%s: packet queued error!\n", __func__);
		return -1;
	}

	return 0;
}

#define BUF_TMP_SIZE 4
#define UACK_LENGTH 2
#define UNAK_LENGTH 2

#define TX_STATE_BUFFER 500
#define TX_STATE_LIMIT 400
char tx_state[TX_STATE_BUFFER] = { 0, 0x55, 0 };
int usb_out_open = 0;

void udc_puts(const char *s)
{
	if (s == NULL)
		return;

	if (strlen(tx_state) + strlen(s) > TX_STATE_LIMIT)
		(void)memset_s(tx_state, TX_STATE_BUFFER, 0, TX_STATE_BUFFER);

	if (strlen(s) > TX_STATE_BUFFER) {
		return;
	} else {
		if (usb_out_open == 1)
			if (strcat_s(tx_state, TX_STATE_BUFFER, s) < 0)
				return;
	}
}

static void uburn_handle_data(struct usb_ep *out_ep, struct usb_request *req)
{
	struct uburn_dev *pdev = (struct uburn_dev *)out_ep->driver_data;
	struct usb_request *out_req = pdev->out_req;
	int ret = 0;

	if (req->actual > rx_length)
		req->actual = rx_length;

	rx_addr += req->actual;
	rx_length -= req->actual;

	if (rx_length > 0) {
		out_req->buf = (unsigned char *)rx_addr;
		out_req->length = rx_length;
		out_req->zero = 0;
		out_req->context = NULL;
		out_req->complete = uburn_handle_data;
		printf("\n\n uburn_handle_data\n");
	} else {
		out_req->buf = pdev->out_bulk_buff;
		out_req->length = pdev->out_ep->maxpacket;
		memset_s(out_req->buf, USB_BULK_BUF_SIZE, 0x0,
			 USB_BULK_BUF_SIZE);
		out_req->zero = 0;
		out_req->context = NULL;
		out_req->complete = usb_burn_protocol;
	}

	//printf("\n\n uburn_recv\n");
	ret = usb_ep_queue(pdev->out_ep, out_req, GFP_ATOMIC);
	if (ret) {
		pr_err("%s: packet queued error!\n", __func__);
	}

	return;
}

static int uburn_recv_data(struct uburn_dev *pdev)
{
	struct usb_request *out_req = pdev->out_req;
	int ret = 0;

	out_req->buf = (unsigned char *)rx_addr;
	out_req->length = rx_length;
	out_req->zero = 0;
	out_req->context = NULL;
	out_req->complete = uburn_handle_data;

	//printf("\n\n uburn_recv\n");
	ret = usb_ep_queue(pdev->out_ep, out_req, GFP_ATOMIC);
	if (ret) {
		pr_err("%s: packet queued error!\n", __func__);
		return -1;
	}

	return 0;
}

void usb_burn_protocol(struct usb_ep *out_ep, struct usb_request *req)
{
	uint8_t *buf = req->buf;
	struct uburn_dev *pdev = (struct uburn_dev *)out_ep->driver_data;
	uint8_t buf_tmp[BUF_TMP_SIZE] = { 0 };
	const char u_ack[] = { 0xAA, 0x00 };
	const char u_nak[] = { 0x55, 0x00 };
	if ((out_ep == NULL) || (req == NULL)) {
		pr_err("%s: NULL error!\n", __func__);
		return;
	}
	usb_state = UBURN_STATE_INIT;
	switch (buf[0]) {
	case USTART:
		uburn_send(pdev, (char *)u_ack, UACK_LENGTH);
		usb_out_open = 1;
	case UHEAD:
		(void)memcpy_s(buf_tmp, BUF_TMP_SIZE, buf + 1, BUF_TMP_SIZE);
		rx_length = 0;
		act_length = 0;
		/* left shift 8/16/24 bit	[5][6][7][8]:buffer number */
		rx_addr = (buf[5] << 24) | (buf[6] << 16) | (buf[7] << 8) |
			  (buf[8]);
		/* left shift 8/16/24 bit	[1][2][3][4]:buffer number */
		rx_length = (buf[1] << 24) | (buf[2] << 16) | (buf[3] << 8) |
			    (buf[4]);

		uburn_send(pdev, (char *)u_ack, UACK_LENGTH);
		if (rx_addr == rx_length) {
			usb_out_open = 1;
			uburn_recv(pdev);
		} else {
			// printf("rx_addr=%#x, rx_length=%#x\n", rx_addr, rx_length);
			uburn_recv_data(pdev);
		}

		usb_state = UBURN_STATE_OK;
		return;
	case UTAIL:
		if (rx_length == act_length) {
			uburn_send(pdev, (char *)u_ack, UACK_LENGTH);
			usb_state = UBURN_STATE_FIN;
		} else {
			uburn_send(pdev, (char *)u_nak, UNAK_LENGTH);
			usb_state = UBURN_STATE_ERR;
		}
		break;
	case UCMD:
		if (strcat_s(tx_state, TX_STATE_BUFFER, " ") < 0)
			return;

		usb_out_open = 1;

		/* If the received command is bootm, disable the USB controller */
		if (strncmp("bootm", buf + 0x3, 5) == 0)
			board_usb_cleanup(0, 0);

		if (run_command(buf + 0x3, 0)) {
			uburn_send_str(pdev, "[EOT](ERROR)\r\n");
		} else {
			if (strcat_s(tx_state, TX_STATE_BUFFER,
				     "[EOT](OK)\r\n") < 0)
				return;

			uburn_send_str(pdev, tx_state);

			uburn_recv(pdev);
			(void)memset_s(tx_state, TX_STATE_BUFFER, 0,
				       TX_STATE_BUFFER);
		}
		return;
	case UDATA:
		(void)memcpy_s((void *)(long)rx_addr, USB_BULK_BUF_SIZE,
			       buf + 1, req->actual - 1);
		rx_addr += (req->actual - 1);
		act_length += (req->actual - 1);
		usb_state = UBURN_STATE_DATA;
		break;
	default:
		break;
	}

	uburn_recv(pdev);
}

static int usb_do_set_config(struct usb_gadget *gadget,
			     const struct usb_ctrlrequest *ctrl)
{
	struct uburn_dev *pdev = get_gadget_data(gadget);
	u16 w_value = le16_to_cpu(ctrl->wValue);
	int ret = 0;

	if ((w_value == 0) || (w_value == CONFIG_VALUE)) {
		pdev->config = (uint8_t)w_value;

		/* Set new configuration */
		if (w_value) {
			/* enable bulk in endpoint */
			ret = usb_ep_enable(pdev->in_ep, &hs_bulk_in);
			if (ret) {
				pr_err("enable %s --> %d error!\n",
				       pdev->in_ep->name, ret);
			}

			/* enable bulk out endpoint */
			ret = usb_ep_enable(pdev->out_ep, &hs_bulk_out);
			if (ret) {
				pr_err("enable %s --> %d error!\n",
				       pdev->out_ep->name, ret);
			}

			/* alloc request */
			pdev->in_req = usb_ep_alloc_request(pdev->in_ep, 0);
			if (!pdev->in_req) {
				pr_err("in_req alloc error!\n");
			}

			pdev->out_req = usb_ep_alloc_request(pdev->out_ep, 0);
			if (!pdev->out_req) {
				pr_err("out_req alloc error!\n");
			}

			usb_gadget_set_state(gadget, USB_STATE_CONFIGURED);

			uburn_send_str(pdev, "start download process.");
			/* Prepare for next bulk transfer */
			ret = uburn_recv(pdev);
			if (ret) {
				pr_err("start uburn error!\n");
			}

		} else {
			usb_gadget_set_state(gadget, USB_STATE_ADDRESS);
		}

	} else {
		pr_err("wValue=%d is error!\n", w_value);
		//todo ep0 stall ?
	}

	return 0;
}

static int uburn_setup(struct usb_gadget *gadget,
		       const struct usb_ctrlrequest *ctrl)
{
	struct uburn_dev *pdev = get_gadget_data(gadget);
	struct usb_request *req = pdev->ctrl_req;
	int value = -EOPNOTSUPP;
	u16 w_index = le16_to_cpu(ctrl->wIndex);
	u16 w_value = le16_to_cpu(ctrl->wValue);
	u16 w_length = le16_to_cpu(ctrl->wLength);

	req->complete = uburn_setup_complete;
	switch (ctrl->bRequest) {
	case USB_REQ_GET_DESCRIPTOR:
		if (ctrl->bRequestType != USB_DIR_IN)
			break;
		value = usb_do_get_descriptor(gadget, ctrl);
		break;
	case USB_REQ_SET_CONFIGURATION:
		if (ctrl->bRequestType != 0)
			break;
		value = usb_do_set_config(gadget, ctrl);
		break;
	case USB_REQ_GET_CONFIGURATION:
		if (ctrl->bRequestType != USB_DIR_IN)
			break;
		*(u8 *)req->buf = pdev->config;
		value = min(w_length, (u16)1);
		break;

	case USB_REQ_SET_INTERFACE:
	case USB_REQ_GET_INTERFACE:
		pr_err("undesired ctrl->bRequest=%d!\n", ctrl->bRequest);
		break;
	default:
		pr_err("unknown control req%02x.%02x v%04x i%04x l%d\n",
		       ctrl->bRequestType, ctrl->bRequest, w_value, w_index,
		       w_length);
	}

	/* respond with data transfer before status phase? */
	if (value >= 0) {
		debug("respond with data transfer before status phase\n");
		req->length = value;
		req->zero = 0; /* value < w_length
				&& (value % gadget->ep0->maxpacket) == 0; */
		value = usb_ep_queue(gadget->ep0, req, GFP_ATOMIC);
		if (value < 0) {
			debug("ep_queue --> %d\n", value);
			req->status = 0;
			uburn_setup_complete(gadget->ep0, req);
		}
	}

	/* host either stalls (value < 0) or reports success */
	return value;
}

static void uburn_disconnect(struct usb_gadget *gadget)
{
	debug("%s...\n", __func__);
}

static void uburn_suspend(struct usb_gadget *gadget)
{
	debug("%s...\n", __func__);
}

static void uburn_resume(struct usb_gadget *gadget)
{
	debug("%s...\n", __func__);
}

int udc_connect(void)
{
	struct uburn_dev *pdev = &g_uburn;

	usb_gadget_initialize(0);

	dcache_disable();

	pdev->uburn_driver.speed = USB_SPEED_HIGH;
	pdev->uburn_driver.bind = uburn_bind;
	pdev->uburn_driver.unbind = uburn_unbind;
	pdev->uburn_driver.setup = uburn_setup;
	pdev->uburn_driver.reset = uburn_disconnect;
	pdev->uburn_driver.disconnect = uburn_disconnect;
	pdev->uburn_driver.suspend = uburn_suspend;
	pdev->uburn_driver.resume = uburn_resume;
	if (usb_gadget_register_driver(&pdev->uburn_driver) < 0) {
		pr_err("usb_gadget_register_driver error!\n");
		goto fail;
	}

	while (1) {
		/* Handle control-c and timeouts */
		if (ctrlc()) {
			pr_err("The remote end did not respond in time.\n");
			goto fail;
		}
		usb_gadget_handle_interrupts(0);
	}

fail:
	dcache_enable();
	return -1;
}
