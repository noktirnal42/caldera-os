#ifndef CALDERA_ARM64_PCI_H
#define CALDERA_ARM64_PCI_H
#include "../../../bootloader/uefi.h"
/* Minimal PCI Express access through a memory-mapped configuration space (ECAM): enumerate devices on the root bus(es) behind the firmware's
 * host bridge, read their capabilities and BARs. The firmware (UEFI) has already assigned BAR addresses and enabled the devices; this code does
 * not assign resources, handle bridges' secondary buses beyond a simple walk, MSI or interrupts. QEMU virt only for now: the ECAM address is
 * fixed (a real port reads it from the device tree or ACPI MCFG). */
#define CALDERA_PCI_ECAM_HIGH 0x4010000000ULL        /* QEMU virt with highmem (the default) */
#define CALDERA_PCI_ECAM_HIGH_SIZE 0x10000000ULL
typedef struct { UINT8 bus, dev, fn; UINT16 vendor, device; UINT8 class_code, subclass; } caldera_pci_dev;
int caldera_pci_init(UINT64 ecam_base, UINT64 ecam_size);            /* map the ECAM window; 1 on success */
UINT32 caldera_pci_cfg_read(const caldera_pci_dev *d, UINT32 off);     /* 32-bit config read (off aligned to 4) */
void caldera_pci_cfg_write(const caldera_pci_dev *d, UINT32 off, UINT32 value);
/* Find the index-th device with this vendor/device id; 1 and *out filled, or 0. */
int caldera_pci_find(UINT16 vendor, UINT16 device, unsigned index, caldera_pci_dev *out);
unsigned caldera_pci_count(void);
int caldera_pci_get(unsigned i, caldera_pci_dev *out);
/* The address of BAR n (0-5), 64-bit BARs combined; 0 if unassigned or an I/O BAR. Sets *size if non-null. Maps the BAR as device memory. */
UINT64 caldera_pci_bar(const caldera_pci_dev *d, unsigned n, UINT64 *size);
/* Offset of the first capability with this id at or after `from` (0 = start of the list); 0 if none. */
UINT32 caldera_pci_cap_next(const caldera_pci_dev *d, UINT32 from, UINT8 id);
void caldera_pci_enable(const caldera_pci_dev *d);                     /* memory space + bus mastering */
#endif
