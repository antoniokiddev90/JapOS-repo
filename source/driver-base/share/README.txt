driver-base 1.0.0 - loadable .jmod hardware drivers for JapOS

Install with:  pkg install driver-base
The 30 modules land in /usr/lib/modules, which modctl searches before
/lib/modules, so they take effect without rebooting and override the
base copies of the same name. Removing the package with
"pkg remove driver-base" removes only the package copies; the base
modules in /lib/modules keep working.

Use as root:
  modctl available     list installed modules and their paths
  modctl load NAME     load a driver and its dependencies
  modctl list          list loaded drivers
  modctl unload NAME   unload a driver

Drivers by type:
  network (7):    rtl8139, virtio-net, ne2k-pci, pcnet, e1000e, igb, r8169
  disk (6):       virtio-blk, nvme, piix-ide, lsi-scsi, virtio-scsi, usb-storage
  pci (4):        pci-core, uhci, ehci, xhci
  filesystem (4): fat32, exfat, iso9660, ext4-ro (all read-only)
  display (3):    bochs-vga, qxl, vmware-svga
  keyboard (2):   ps2-keyboard, usb-hid-keyboard
  custom (4):     virtio-rng, serial16550, ac97, i6300esb-watchdog

Hardware drivers depend on pci-core, except usb-storage and
usb-hid-keyboard, which accept any USB controller (uhci, ehci or
xhci) through depends-any. A driver whose PCI device is absent is
refused at load. See docs/drivers.md in the JapOS repository.
