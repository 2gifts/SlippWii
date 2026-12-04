#ifndef MOCK_USB_H
#define MOCK_USB_H
#include "global.h"
#define USB_CTRLTYPE_DIR_HOST2DEVICE (0<<7)
#define USB_CTRLTYPE_DIR_DEVICE2HOST (1<<7)
#define USB_CTRLTYPE_TYPE_VENDOR (2<<5)
#define USB_CTRLTYPE_REC_DEVICE 0
#define USB_REQ_SETADDRESS 0x05
s32 USB_Initialize(void);
s32 USB_ReadBlkMsg(s32 fd,u8 ep,u16 len,void *data);
s32 USB_WriteBlkMsg(s32 fd,u8 ep,u16 len,void *data);
s32 USB_ReadCtrlMsg(s32 fd,u8 rt,u8 rq,u16 v,u16 i,u16 len,void *data);
s32 USB_WriteCtrlMsg(s32 fd,u8 rt,u8 rq,u16 v,u16 i,u16 len,void *data);
s32 USB_ClearHalt(s32 fd,u8 ep);
#endif
