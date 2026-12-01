#ifndef CALDERA_FDT_H
#define CALDERA_FDT_H
#include <stddef.h>
#include <stdint.h>
#include "platform.h"
/* A minimal flattened device tree (DTB) reader, enough to find the PCI Express ECAM window the firmware describes instead of assuming QEMU's address.
 * Every offset and length is bounds-checked against the size given, so a corrupt or hostile blob yields 0, never an out-of-range read. Pure, host-tested
 * against `dtc` output of real QEMU device trees and fuzzed. */
/* The first `reg` (address, size) of a node whose `compatible` list contains "pci-host-ecam-generic", using the #address-cells/#size-cells in force
 * (1 or 2 cells each). Returns 1 and fills base/size, or 0 if there is no such node or the blob is invalid. */
int caldera_fdt_find_ecam(const uint8_t *dtb, size_t max_len, uint64_t *base, uint64_t *size);
/* The interrupt controller (a node compatible with arm,gic-400 / arm,cortex-a15-gic / arm,gic-v3, ...), a PL011 serial port and the timer node's interrupts (the non-secure physical timer is its second
 * entry), with the same bounds checks. Returns the PLAT_* bits found; *p is zeroed first. */
int caldera_fdt_platform(const uint8_t *dtb, size_t max_len, caldera_platform *p);
#endif
