#pragma once
// The desktop editor's link: a line protocol on the USB Serial/JTAG port, the
// same USB-C port esptool flashes through. See docs/USB_LINK.md.
//
// Only boards whose USB port is not a USB host build it (COYOPEDAL_USB_LINK):
// on those the port is the chip's own serial device, so a computer can edit
// the pedal while it plays and still reset it into the ROM bootloader.

#ifdef __cplusplus
extern "C" {
#endif

// Starts the link task. `audio` is false on a maintenance boot, where model
// uploads are accepted and live edits are not.
void coyopedal_usb_link_start(bool audio);

#ifdef __cplusplus
}
#endif
