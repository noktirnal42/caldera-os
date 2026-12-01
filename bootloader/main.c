#include "uefi.h"
#include "../kernel/bootcfg.h"
#include "../kernel/fdt.h"
#include "../kernel/acpi.h"
#include "../kernel/platform.h"
static const UINT8 *phys_read(void *ctx, UINT64 phys, UINT64 len) { (void)ctx; (void)len; return (const UINT8 *)(UINTN)phys; }
#include "../kernel/crypto/sha256.h"

static EFI_SYSTEM_TABLE *g_system_table;
static EFI_HANDLE g_image_handle;

static void output(CHAR16 *message) {
    if (g_system_table && g_system_table->ConOut && g_system_table->ConOut->OutputString) {
        g_system_table->ConOut->OutputString(g_system_table->ConOut, message);
    }
}

static int failed(EFI_STATUS status) {
    return status != EFI_SUCCESS;
}

static EFI_STATUS locate(EFI_GUID *guid, void **interface) {
    return g_system_table->BootServices->LocateProtocol(guid, 0, interface);
}

#define CFG_PATH L"\\EFI\\CALDERA\\BOOT.CFG"
static EFI_FILE_PROTOCOL *open_root(void) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0; EFI_FILE_PROTOCOL *root = 0; EFI_LOADED_IMAGE_PROTOCOL *li = 0;
    if (failed(g_system_table->BootServices->HandleProtocol(g_image_handle, (EFI_GUID *)&EFI_LOADED_IMAGE_PROTOCOL_GUID, (void **)&li)) || !li || !li->DeviceHandle) return 0;
    if (failed(g_system_table->BootServices->HandleProtocol(li->DeviceHandle, (EFI_GUID *)&EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, (void **)&fs)) || !fs) return 0;
    if (failed(fs->OpenVolume(fs, &root))) return 0;
    return root;
}
/* BOOT.CFG: read it (missing or damaged means "active A"), and write it back whole (delete + create: a shorter file must not keep an old tail). */
static int read_cfg(caldera_bootcfg *cfg) {
    static char text[BOOTCFG_MAX_BYTES + 1];
    EFI_FILE_PROTOCOL *root = open_root(), *f = 0; bootcfg_default(cfg);
    if (!root) return 0;
    static CHAR16 path[] = CFG_PATH;
    if (failed(root->Open(root, &f, path, EFI_FILE_MODE_READ, 0)) || !f) { root->Close(root); return 0; }
    UINTN n = sizeof text; EFI_STATUS st = f->Read(f, &n, text); f->Close(f); root->Close(root);
    if (failed(st) || n == 0 || n > BOOTCFG_MAX_BYTES) return 0;
    if (bootcfg_parse(text, n, cfg) != BOOTCFG_OK) { bootcfg_default(cfg); output(L"Caldera loader: BOOT.CFG is damaged; using slot A.\r\n"); return 0; }
    return 1;
}
static int write_cfg(const caldera_bootcfg *cfg) {
    static char text[BOOTCFG_MAX_BYTES + 1];
    UINTN n = bootcfg_format(cfg, text, sizeof text); if (!n) return 0;
    EFI_FILE_PROTOCOL *root = open_root(), *f = 0; if (!root) return 0;
    static CHAR16 path[] = CFG_PATH;
    if (!failed(root->Open(root, &f, path, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0)) && f) f->Delete(f);      /* Delete also closes the handle */
    f = 0;
    EFI_STATUS st = root->Open(root, &f, path, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
    int ok = 0;
    if (!failed(st) && f) { UINTN w = n; ok = !failed(f->Write(f, &w, text)) && w == n; if (f->Flush) f->Flush(f); f->Close(f); }
    root->Close(root);
    return ok;
}

static EFI_STATUS load_kernel(CHAR16 *path, const UINT8 *want_hash, EFI_PHYSICAL_ADDRESS *kernel_address, UINTN *kernel_size) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    EFI_FILE_PROTOCOL *root = 0;
    EFI_FILE_PROTOCOL *kernel_file = 0;
    EFI_LOADED_IMAGE_PROTOCOL *loaded_image = 0;
    EFI_STATUS status = g_system_table->BootServices->HandleProtocol(
        g_image_handle, (EFI_GUID *)&EFI_LOADED_IMAGE_PROTOCOL_GUID, (void **)&loaded_image);
    if (failed(status)) return status;
    if (!loaded_image || !loaded_image->DeviceHandle) return (EFI_STATUS)0x800000000000000EULL;
    status = g_system_table->BootServices->HandleProtocol(
        loaded_image->DeviceHandle, (EFI_GUID *)&EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, (void **)&file_system);
    if (failed(status) || !file_system) {
        return failed(status) ? status : (EFI_STATUS)0x800000000000000EULL;
    }

    status = file_system->OpenVolume(file_system, &root);
    if (failed(status) || !root) {
        return status;
    }

    status = root->Open(root, &kernel_file, path, EFI_FILE_MODE_READ, 0);
    if (failed(status) || !kernel_file) {
        root->Close(root);
        return status;
    }

    UINTN capacity = 1024 * 1024;
    void *staging = 0;
    status = g_system_table->BootServices->AllocatePool(EFI_LOADER_DATA, capacity, &staging);
    if (failed(status) || !staging) {
        kernel_file->Close(kernel_file);
        root->Close(root);
        return status;
    }

    UINTN bytes_read = capacity;
    status = kernel_file->Read(kernel_file, &bytes_read, staging);
    kernel_file->Close(kernel_file);
    root->Close(root);
    if (failed(status) || bytes_read == 0 || bytes_read == capacity) {
        return status ? status : (EFI_STATUS)1;
    }
    if (want_hash) {                                                                 /* a corrupt or swapped slot is never booted */
        UINT8 digest[32]; caldera_sha256(staging, bytes_read, digest);
        if (!caldera_digest_equal(digest, want_hash, 32)) return (EFI_STATUS)0x800000000000001AULL;     /* EFI_SECURITY_VIOLATION */
    }
#ifdef CALDERA_ARM64
    if (bytes_read > 0x80000) return (EFI_STATUS)0x8000000000000004ULL;   /* the file; its zeroed bss and the stack come on top, inside the reserved 1.25 MiB */
#endif

#ifdef CALDERA_ARM64
    /* Reserve kernel image, zeroed BSS and a dedicated early stack: 2.25 MiB from 0x42000000. */
    UINTN pages = (CALDERA_RESERVE_END - 0x42000000ull) / 0x1000;
#else
    UINTN pages = (bytes_read + 0xFFF) / 0x1000;
#endif
#ifdef CALDERA_ARM64
    EFI_PHYSICAL_ADDRESS destination = 0x42000000;
#else
    EFI_PHYSICAL_ADDRESS destination = 0x100000;
#endif
    status = g_system_table->BootServices->AllocatePages(
        EFI_ALLOCATE_ADDRESS,
        EFI_LOADER_CODE,
        pages,
        &destination
    );
    if (failed(status)) {
        return status;
    }

    UINT8 *source_bytes = (UINT8 *)staging;
    UINT8 *destination_bytes = (UINT8 *)(UINTN)destination;
#ifdef CALDERA_ARM64
    for (UINTN index = 0; index < pages * 0x1000; ++index) {
        destination_bytes[index] = 0;
    }
#endif
    for (UINTN index = 0; index < bytes_read; ++index) {
        destination_bytes[index] = source_bytes[index];
    }

#ifdef CALDERA_ARM64
    /* Synchronize instruction and data caches after loading executable bytes. */
    UINT64 ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    UINTN dline = 4ULL << ((ctr >> 16) & 15);
    UINTN iline = 4ULL << (ctr & 15);
    for (UINTN address = destination & ~(dline - 1); address < destination + bytes_read; address += dline) {
        __asm__ volatile("dc cvau, %0" :: "r"(address) : "memory");
    }
    __asm__ volatile("dsb ish" ::: "memory");
    for (UINTN address = destination & ~(iline - 1); address < destination + bytes_read; address += iline) {
        __asm__ volatile("ic ivau, %0" :: "r"(address) : "memory");
    }
    __asm__ volatile("dsb ish; isb" ::: "memory");
#endif

    *kernel_address = destination;
    *kernel_size = bytes_read;
    return EFI_SUCCESS;
}

static EFI_STATUS exit_boot_services(CALDERA_HANDOFF *handoff) {
    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN descriptor_size = 0;
    UINT32 descriptor_version = 0;
    EFI_STATUS status = g_system_table->BootServices->GetMemoryMap(
        &map_size, 0, &map_key, &descriptor_size, &descriptor_version
    );
    if (status != EFI_BUFFER_TOO_SMALL || descriptor_size == 0) {
        return status;
    }

    if (descriptor_size > (~(UINTN)0 - map_size) / 16) return (EFI_STATUS)0x8000000000000009ULL;
    map_size += descriptor_size * 16;
    UINTN capacity = map_size;
    void *memory_map = 0;
    status = g_system_table->BootServices->AllocatePool(EFI_LOADER_DATA, map_size, &memory_map);
    if (failed(status)) {
        return status;
    }

    for (UINTN attempt = 0; attempt < 3; ++attempt) {
        map_size = capacity;
        status = g_system_table->BootServices->GetMemoryMap(
            &map_size, memory_map, &map_key, &descriptor_size, &descriptor_version
        );
        if (failed(status)) return status;
        handoff->MemoryMap = (UINT64)(UINTN)memory_map;
        handoff->MemoryMapSize = map_size;
        handoff->MemoryDescriptorSize = descriptor_size;
        status = g_system_table->BootServices->ExitBootServices(g_image_handle, map_key);
        if (status == EFI_SUCCESS || status != (EFI_STATUS)0x8000000000000002ULL) return status;
    }
    return status;
}

EFI_STATUS efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table) {
    g_image_handle = image_handle;
    g_system_table = system_table;
    output(L"Caldera loader: starting Strata...\r\n");

    EFI_GRAPHICS_OUTPUT_PROTOCOL *graphics = 0;
    EFI_STATUS graphics_status = locate((EFI_GUID *)&EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID, (void **)&graphics);

    EFI_PHYSICAL_ADDRESS kernel_address = 0;
    UINTN kernel_size = 0;
    EFI_STATUS status = (EFI_STATUS)1;
    caldera_bootcfg cfg; int have_cfg = read_cfg(&cfg);
    bootcfg_choice choice = bootcfg_choose(&cfg);
    if (choice.must_write && !write_cfg(&cfg)) output(L"Caldera loader: warning: BOOT.CFG could not be updated.\r\n");
    char slot = choice.slot; int trial = choice.trial;
    for (int attempt = 0; attempt < 2; ++attempt) {
        static CHAR16 path_a[] = L"\\EFI\\CALDERA\\KERNELA.BIN"; static CHAR16 path_b[] = L"\\EFI\\CALDERA\\KERNELB.BIN"; static CHAR16 path_legacy[] = L"\\EFI\\CALDERA\\KERNEL.BIN";
        int k = slot == 'B';
        status = load_kernel(k ? path_b : path_a, cfg.has_hash[k] ? cfg.hash[k] : 0, &kernel_address, &kernel_size);
        if (failed(status) && !have_cfg && !k) status = load_kernel(path_legacy, 0, &kernel_address, &kernel_size);       /* a card made before slots existed */
        if (!failed(status)) break;
        static CHAR16 msg[] = L"Caldera loader: slot X could not be loaded or did not match its hash.\r\n"; msg[21] = (CHAR16)slot;
        output(msg);
        char next = bootcfg_slot_failed(&cfg, slot);
        if (have_cfg || next) write_cfg(&cfg);
        if (!next) break;
        slot = next; trial = cfg.trial == slot;
    }
    if (failed(status)) {
        output(L"Caldera loader: no bootable kernel.\r\n");
        return status;
    }
    { static CHAR16 msg[] = L"Caldera loader: booting slot X (active)\r\n"; msg[29] = (CHAR16)slot;
      if (trial) { static CHAR16 t[] = L"Caldera loader: booting slot X (TRIAL, N tries left after this)\r\n"; t[29] = (CHAR16)slot; t[39] = (CHAR16)('0' + cfg.tries); output(t); } else output(msg); }

    CALDERA_HANDOFF handoff = {0};
    caldera_platform plat_a = {0}, plat_d = {0};
    if (g_system_table->ConfigurationTable) {                          /* the device tree the firmware passes: where is the PCI configuration window? */
        EFI_CONFIGURATION_TABLE *ct = (EFI_CONFIGURATION_TABLE *)g_system_table->ConfigurationTable;
        for (UINTN i = 0; i < g_system_table->NumberOfTableEntries; ++i) {
            const EFI_GUID *g = &ct[i].VendorGuid; const EFI_GUID *w = &EFI_DTB_TABLE_GUID; int same = g->Data1 == w->Data1 && g->Data2 == w->Data2 && g->Data3 == w->Data3;
            for (int k = 0; k < 8; ++k) same = same && g->Data4[k] == w->Data4[k];
            const EFI_GUID *a = &EFI_ACPI_20_TABLE_GUID; int acpi = g->Data1 == a->Data1 && g->Data2 == a->Data2 && g->Data3 == a->Data3; for (int k = 0; k < 8; ++k) acpi = acpi && g->Data4[k] == a->Data4[k];
            if (acpi && ct[i].VendorTable && !handoff.EcamBase) { UINT64 b = 0, s = 0; if (caldera_acpi_find_ecam((UINT64)(UINTN)ct[i].VendorTable, phys_read, 0, &b, &s)) { handoff.EcamBase = b; handoff.EcamSize = s; } }
            if (same && ct[i].VendorTable) { UINT64 b = 0, s = 0; if (caldera_fdt_find_ecam((const UINT8 *)ct[i].VendorTable, 0x1000000, &b, &s)) { handoff.EcamBase = b; handoff.EcamSize = s; } }
            if (acpi && ct[i].VendorTable && !(plat_a.have)) caldera_acpi_platform((UINT64)(UINTN)ct[i].VendorTable, phys_read, 0, &plat_a);
            if (same && ct[i].VendorTable && !(plat_d.have)) caldera_fdt_platform((const UINT8 *)ct[i].VendorTable, 0x1000000, &plat_d);
        }
    }
    {   /* the firmware's own description of the interrupt controller, serial port and timer (ACPI first, the device tree for whatever it lacks) */
        caldera_platform m = plat_a; UINT32 src = plat_a.have ? 1u : 0u;
        if (!(m.have & PLAT_GIC) && (plat_d.have & PLAT_GIC)) { m.have |= PLAT_GIC; m.gic_version = plat_d.gic_version; m.gicd_base = plat_d.gicd_base; m.gicc_base = plat_d.gicc_base; m.gicr_base = plat_d.gicr_base; m.gicr_size = plat_d.gicr_size; src |= 2u; }
        if (!(m.have & PLAT_UART) && (plat_d.have & PLAT_UART)) { m.have |= PLAT_UART; m.uart_kind = plat_d.uart_kind; m.uart_base = plat_d.uart_base; m.uart_intid = plat_d.uart_intid; src |= 2u; }
        else if ((m.have & PLAT_UART) && !m.uart_intid && (plat_d.have & PLAT_UART) && plat_d.uart_base == m.uart_base) { m.uart_intid = plat_d.uart_intid; src |= 2u; }
        if (!(m.have & PLAT_MSI) && (plat_d.have & PLAT_MSI) && (m.have & PLAT_GIC) && m.gic_version == 2) { m.have |= PLAT_MSI; m.msi_base = plat_d.msi_base; src |= 2u; }
        if (!(m.have & PLAT_SMP) && (plat_d.have & PLAT_SMP)) { m.have |= PLAT_SMP; m.psci = plat_d.psci; m.ncpu = plat_d.ncpu; for (int c = 0; c < PLAT_MAX_CPUS; ++c) m.cpu_mpidr[c] = plat_d.cpu_mpidr[c]; src |= 2u; }
        if (!(m.have & PLAT_TIMER) && (plat_d.have & PLAT_TIMER)) { m.have |= PLAT_TIMER; m.timer_intid = plat_d.timer_intid; src |= 2u; }
        handoff.PlatMagic = CALDERA_PLAT_MAGIC; handoff.PlatHave = m.have; handoff.GicVersion = m.gic_version; handoff.UartKind = m.uart_kind; handoff.TimerIntid = m.timer_intid; handoff.UartIntid = m.uart_intid;
        handoff.PlatSource = src; handoff.GicdBase = m.gicd_base; handoff.GiccBase = m.gicc_base; handoff.GicrBase = m.gicr_base; handoff.GicrSize = m.gicr_size; handoff.UartBase = m.uart_base; handoff.MsiBase = (m.have & PLAT_MSI) ? m.msi_base : 0;
        if (m.have & PLAT_SMP) { handoff.Psci = m.psci; handoff.NCpu = m.ncpu; for (int c = 0; c < PLAT_MAX_CPUS; ++c) handoff.CpuMpidr[c] = m.cpu_mpidr[c]; }
    }
    if (!failed(graphics_status) && graphics && graphics->Mode && graphics->Mode->Info) {
        handoff.FrameBufferBase = graphics->Mode->FrameBufferBase;
        handoff.FrameBufferSize = graphics->Mode->FrameBufferSize;
        handoff.Width = graphics->Mode->Info->HorizontalResolution;
        handoff.Height = graphics->Mode->Info->VerticalResolution;
        handoff.PixelsPerScanLine = graphics->Mode->Info->PixelsPerScanLine;
        handoff.PixelFormat = graphics->Mode->Info->PixelFormat;
    }

    handoff.ReserveMagic = CALDERA_RESERVE_MAGIC; handoff.ReserveEnd = CALDERA_RESERVE_END;
    handoff.BootSlot = (UINT32)(unsigned char)slot; handoff.BootTrial = trial ? 1u : 0u;
    status = exit_boot_services(&handoff);
    if (failed(status)) {
        /* Firmware services may be partially shut down after an attempted exit. */
        return status;
    }

    typedef void (*KERNEL_ENTRY)(CALDERA_HANDOFF *);
    KERNEL_ENTRY entry = (KERNEL_ENTRY)(UINTN)kernel_address;
    entry(&handoff);
    (void)kernel_size;
    for (;;) {
    }
}
