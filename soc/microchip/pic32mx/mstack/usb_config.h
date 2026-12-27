/*
 * USB CDC-ACM configuration for M-Stack on PIC32MX795F512L.
 * Based on signal11/m-stack apps/cdc_acm/usb_config.h (Apache-2.0).
 * Interrupt mode: Zephyr connects the USB EIC vector to usb_service().
 */

#ifndef ZEPHYR_PIC32MX_MSTACK_USB_CONFIG_H_
#define ZEPHYR_PIC32MX_MSTACK_USB_CONFIG_H_

#define NUM_ENDPOINT_NUMBERS 2
#define EP_0_LEN 8
#define EP_1_OUT_LEN 1
#define EP_1_IN_LEN 10
#define EP_2_LEN 64
#define EP_2_OUT_LEN EP_2_LEN
#define EP_2_IN_LEN EP_2_LEN

#define NUMBER_OF_CONFIGURATIONS 1

/* PIC32MX supports full ping-pong on all endpoints only. */
#define PPB_MODE PPB_ALL

/* Interrupt-driven operation: Zephyr's EIC ISR calls usb_service(). */
#define USB_USE_INTERRUPTS

#define USB_DEVICE_DESCRIPTOR this_device_descriptor
#define USB_CONFIG_DESCRIPTOR_MAP usb_application_config_descs
#define USB_STRING_DESCRIPTOR_FUNC usb_application_get_string

/* CDC ACM control requests (needed by Linux cdc_acm for termios ioctls). */
#define CDC_SET_LINE_CODING_CALLBACK      pic32mx_cdc_set_line_coding
#define CDC_GET_LINE_CODING_CALLBACK      pic32mx_cdc_get_line_coding
#define CDC_SET_CONTROL_LINE_STATE_CALLBACK pic32mx_cdc_set_control_line_state
#define CDC_SEND_BREAK_CALLBACK           pic32mx_cdc_send_break
#define UNKNOWN_SETUP_REQUEST_CALLBACK    pic32mx_cdc_setup_request

#endif /* ZEPHYR_PIC32MX_MSTACK_USB_CONFIG_H_ */
