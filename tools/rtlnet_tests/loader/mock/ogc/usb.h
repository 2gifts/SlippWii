#ifndef MOCK_USB_H
#define MOCK_USB_H
#include "../gctypes.h"
#define USB_CTRLTYPE_DIR_HOST2DEVICE (0<<7)
#define USB_CTRLTYPE_DIR_DEVICE2HOST (1<<7)
#define USB_CTRLTYPE_TYPE_VENDOR (2<<5)
#define USB_CTRLTYPE_REC_DEVICE 0
#define USB_REQ_SETADDRESS 0x05
#define USB_ENDPOINT_IN 0x80
typedef struct { u8 bLength,bDescriptorType,bEndpointAddress,bmAttributes; u16 wMaxPacketSize; u8 bInterval; } usb_endpointdesc;
typedef struct { u8 bLength,bDescriptorType,bInterfaceNumber,bAlternateSetting,bNumEndpoints,bInterfaceClass,bInterfaceSubClass,bInterfaceProtocol,iInterface; u8*extra; u16 extra_size; usb_endpointdesc*endpoints; } usb_interfacedesc;
typedef struct { u8 bLength,bDescriptorType; u16 wTotalLength; u8 bNumInterfaces,bConfigurationValue,iConfiguration,bmAttributes,bMaxPower; usb_interfacedesc*interfaces; } usb_configurationdesc;
typedef struct { u8 bLength,bDescriptorType; u16 bcdUSB; u8 bDeviceClass,bDeviceSubClass,bDeviceProtocol,bMaxPacketSize0; u16 idVendor,idProduct,bcdDevice; u8 iManufacturer,iProduct,iSerialNumber,bNumConfigurations; usb_configurationdesc*configurations; } usb_devdesc;
typedef struct { s32 device_id; u16 vid; u16 pid; u32 token; } usb_device_entry;
s32 USB_Initialize(void);
s32 USB_OpenDevice(s32 device_id,u16 vid,u16 pid,s32 *fd);
s32 USB_CloseDevice(s32 *fd);
s32 USB_GetDescriptors(s32 fd, usb_devdesc *udd);
void USB_FreeDescriptors(usb_devdesc *udd);
s32 USB_ReadBlkMsg(s32 fd,u8 bEndpoint,u16 wLength,void *rpData);
s32 USB_WriteBlkMsg(s32 fd,u8 bEndpoint,u16 wLength,void *rpData);
s32 USB_ReadCtrlMsg(s32 fd,u8 bmRequestType,u8 bmRequest,u16 wValue,u16 wIndex,u16 wLength,void *rpData);
s32 USB_WriteCtrlMsg(s32 fd,u8 bmRequestType,u8 bmRequest,u16 wValue,u16 wIndex,u16 wLength,void *rpData);
s32 USB_SetConfiguration(s32 fd, u8 configuration);
s32 USB_ClearHalt(s32 fd, u8 endpointAddress);
s32 USB_GetDeviceList(usb_device_entry *descr_buffer,u8 num_descr,u8 interface_class,u8 *cnt_descr);
#endif
