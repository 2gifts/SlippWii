#ifndef RTLNET_LOADER_H
#define RTLNET_LOADER_H

/* Finds a Realtek USB LAN adapter, sets it up and hands it to the kernel
 * (common/include/RtlNet.h). Call after the IOS reload, just before the
 * devices are closed. usb_in_use: the USB drive is mounted (its shutdown
 * closes USB); otherwise this closes what it opened. */
void RtlNet_Handoff(int usb_in_use);

#endif
