#include "uefi.h"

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

static EFI_STATUS load_kernel(EFI_PHYSICAL_ADDRESS *kernel_address, UINTN *kernel_size) {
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

    CHAR16 path[] = L"\\EFI\\CALDERA\\KERNEL.BIN";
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
#ifdef CALDERA_ARM64
    if (bytes_read > 0x80000) return (EFI_STATUS)0x8000000000000004ULL;   /* the file; its zeroed bss and the stack come on top, inside 1 MiB */
#endif

#ifdef CALDERA_ARM64
    /* Reserve kernel image, zeroed BSS and a dedicated early stack: 1 MiB from 0x42000000. */
    UINTN pages = 256;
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
    EFI_STATUS status = load_kernel(&kernel_address, &kernel_size);
    if (failed(status)) {
        output(L"Caldera loader: KERNEL.BIN could not be loaded.\r\n");
        return status;
    }

    CALDERA_HANDOFF handoff = {0};
    if (!failed(graphics_status) && graphics && graphics->Mode && graphics->Mode->Info) {
        handoff.FrameBufferBase = graphics->Mode->FrameBufferBase;
        handoff.FrameBufferSize = graphics->Mode->FrameBufferSize;
        handoff.Width = graphics->Mode->Info->HorizontalResolution;
        handoff.Height = graphics->Mode->Info->VerticalResolution;
        handoff.PixelsPerScanLine = graphics->Mode->Info->PixelsPerScanLine;
        handoff.PixelFormat = graphics->Mode->Info->PixelFormat;
    }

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
