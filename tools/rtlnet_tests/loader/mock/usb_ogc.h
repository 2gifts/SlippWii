#ifndef MOCK_USB_OGC_H
#define MOCK_USB_OGC_H
#include "gctypes.h"
#include "ogc/usb.h"
s32 USB_OGC_Initialize(void);
s32 USB_OGC_Deinitialize(void);
s32 USB_OGC_OpenDevice(s32 device_id,u16 vid,u16 pid,s32 *fd);
s32 USB_OGC_CloseDevice(s32 *fd);
s32 USB_OGC_GetDescriptors(s32 fd, usb_devdesc *udd);
void USB_OGC_FreeDescriptors(usb_devdesc *udd);
s32 USB_OGC_ReadBlkMsg(s32 fd,u8 bEndpoint,u16 wLength,void *rpData);
s32 USB_OGC_WriteBlkMsg(s32 fd,u8 bEndpoint,u16 wLength,void *rpData);
s32 USB_OGC_ReadCtrlMsg(s32 fd,u8 bmRequestType,u8 bmRequest,u16 wValue,u16 wIndex,u16 wLength,void *rpData);
s32 USB_OGC_WriteCtrlMsg(s32 fd,u8 bmRequestType,u8 bmRequest,u16 wValue,u16 wIndex,u16 wLength,void *rpData);
s32 USB_OGC_SetConfiguration(s32 fd, u8 configuration);
s32 USB_OGC_ClearHalt(s32 fd, u8 endpointAddress);
s32 USB_OGC_GetDeviceList(usb_device_entry *descr_buffer,u8 num_descr,u8 interface_class,u8 *cnt_descr);
#endif
