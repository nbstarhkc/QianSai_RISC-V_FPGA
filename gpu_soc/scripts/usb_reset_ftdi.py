"""Force a USB port reset on the on-board FT4232H so a wedged MPSSE
state machine re-enumerates.  Read-only with respect to the FPGA: it never
touches Flash or the design."""
import sys
import time

import usb.core
import usb.util

VID, PID = 0x0403, 0x6011


def find():
    return usb.core.find(idVendor=VID, idProduct=PID)


def main():
    dev = find()
    if dev is None:
        sys.exit('FT4232H not present')
    print(f'before: bus {dev.bus} addr {dev.address}')
    try:
        dev.reset()
        print('libusb reset_device() returned OK')
    except usb.core.USBError as exc:
        print(f'reset_device() failed: {exc}')
    finally:
        usb.util.dispose_resources(dev)
    time.sleep(3)
    dev = find()
    if dev is None:
        sys.exit('FT4232H vanished after reset (re-enumeration in flight)')
    print(f'after : bus {dev.bus} addr {dev.address}')
    usb.util.dispose_resources(dev)


if __name__ == '__main__':
    main()
