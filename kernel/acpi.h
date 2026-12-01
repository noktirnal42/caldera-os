#ifndef CALDERA_ACPI_H
#define CALDERA_ACPI_H
#include <stdint.h>
#include "platform.h"
/* The one piece of ACPI the loader needs: the PCI Express configuration window from the MCFG table, reached through the RSDP the firmware's configuration
 * table hands over (RSDP -> XSDT -> MCFG). Signatures, lengths and checksums are checked; tables are read through `read`, a callback that returns a pointer to
 * `len` readable bytes at a physical address (identity in the loader; a bounds-checked buffer in the host test), or 0. */
typedef const uint8_t *(*caldera_acpi_read)(void *ctx, uint64_t phys, uint64_t len);
int caldera_acpi_find_ecam(uint64_t rsdp, caldera_acpi_read read, void *ctx, uint64_t *base, uint64_t *size);   /* the first segment-0 entry; 1 on success */
/* The interrupt controller (MADT: GICD, GICC or GICR entries), the serial port (SPCR) and the EL1 physical timer (GTDT), through the same RSDP -> XSDT walk. Returns the PLAT_* bits found (0 if the tables
 * are unusable); *p is zeroed first. Each table is checksummed before it is read. */
int caldera_acpi_platform(uint64_t rsdp, caldera_acpi_read read, void *ctx, caldera_platform *p);
#endif
