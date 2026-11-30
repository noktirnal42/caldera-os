typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef long long int64_t;

typedef struct {
    uint64_t framebuffer_base;
    uint64_t framebuffer_size;
    uint32_t width;
    uint32_t height;
    uint32_t pixels_per_scanline;
    uint32_t pixel_format;
    uint64_t memory_map;
    uint64_t memory_map_size;
    uint64_t memory_descriptor_size;
} caldera_handoff_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} descriptor_pointer_t;

typedef struct __attribute__((packed)) {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attributes;
    uint16_t offset_middle;
    uint32_t offset_high;
    uint32_t reserved;
} idt_entry_t;

typedef struct {
    uint32_t type;
    uint32_t reserved;
    uint64_t physical_start;
    uint64_t virtual_start;
    uint64_t number_of_pages;
    uint64_t attribute;
} efi_memory_descriptor_t;

extern void caldera_load_gdt(const descriptor_pointer_t *pointer);
extern void caldera_load_idt(const descriptor_pointer_t *pointer);
extern void caldera_default_interrupt(void);
extern void caldera_timer_interrupt(void);

static uint64_t gdt[3] = {
    0x0000000000000000ULL,
    0x00AF9A000000FFFFULL,
    0x00AF92000000FFFFULL,
};
static idt_entry_t idt[256];
static volatile uint64_t scheduler_ticks;

static void serial_write(const char *text);
static void serial_hex32(uint32_t value);
static void serial_hex64(uint64_t value);
static inline void io_out8(uint16_t port, uint8_t value);

static void cpu_tables_init(void) {
    descriptor_pointer_t gdt_pointer = {
        (uint16_t)(sizeof(gdt) - 1), (uint64_t)gdt
    };
    descriptor_pointer_t idt_pointer = {
        (uint16_t)(sizeof(idt) - 1), (uint64_t)idt
    };

    for (uint32_t index = 0; index < 256; ++index) {
        uint64_t address = (uint64_t)(void *)
            (index == 0x20 ? caldera_timer_interrupt : caldera_default_interrupt);
        idt[index].offset_low = (uint16_t)(address & 0xFFFF);
        idt[index].selector = 0x08;
        idt[index].ist = 0;
        idt[index].type_attributes = 0x8E;
        idt[index].offset_middle = (uint16_t)((address >> 16) & 0xFFFF);
        idt[index].offset_high = (uint32_t)(address >> 32);
        idt[index].reserved = 0;
    }

    caldera_load_gdt(&gdt_pointer);
    caldera_load_idt(&idt_pointer);
}

void caldera_timer_tick(void) {
    ++scheduler_ticks;
}

static void timer_init(void) {
    /* Remap the legacy PIC so IRQ0 lands on the timer gate at vector 0x20. */
    io_out8(0x20, 0x11);
    io_out8(0xA0, 0x11);
    io_out8(0x21, 0x20);
    io_out8(0xA1, 0x28);
    io_out8(0x21, 0x04);
    io_out8(0xA1, 0x02);
    io_out8(0x21, 0x01);
    io_out8(0xA1, 0x01);

    /* PIT channel 0, mode 3, approximately 100 Hz. */
    uint16_t divisor = 11931;
    io_out8(0x43, 0x36);
    io_out8(0x40, (uint8_t)(divisor & 0xFF));
    io_out8(0x40, (uint8_t)(divisor >> 8));

    /* Unmask only IRQ0 on the master PIC. */
    io_out8(0x21, 0xFE);
    io_out8(0xA1, 0xFF);
}

static inline void enable_interrupts(void) {
    __asm__ volatile ("sti");
}

static uint64_t find_conventional_memory(const caldera_handoff_t *handoff, uint64_t *bytes) {
    if (!handoff || !handoff->memory_map || !handoff->memory_descriptor_size) {
        *bytes = 0;
        return 0;
    }

    uint64_t offset = 0;
    while (offset + handoff->memory_descriptor_size <= handoff->memory_map_size) {
        const efi_memory_descriptor_t *descriptor =
            (const efi_memory_descriptor_t *)(handoff->memory_map + offset);
        if (descriptor->type == 7 && descriptor->physical_start >= 0x200000 && descriptor->number_of_pages) {
            *bytes = descriptor->number_of_pages * 4096ULL;
            return descriptor->physical_start;
        }
        offset += handoff->memory_descriptor_size;
    }

    *bytes = 0;
    return 0;
}

static uint64_t physical_page_cursor;
static uint64_t physical_page_limit;

static void memory_init(const caldera_handoff_t *handoff) {
    uint64_t bytes = 0;
    uint64_t base = find_conventional_memory(handoff, &bytes);
    physical_page_cursor = (base + 0xFFF) & ~0xFFFULL;
    physical_page_limit = base + bytes;
}

static void *physical_page_alloc(void) {
    if (physical_page_cursor == 0 || physical_page_cursor + 0x1000 > physical_page_limit) {
        return 0;
    }

    uint8_t *page = (uint8_t *)(uint64_t)physical_page_cursor;
    physical_page_cursor += 0x1000;
    for (uint64_t index = 0; index < 0x1000; ++index) {
        page[index] = 0;
    }
    return page;
}

static void debug_memory_map(const caldera_handoff_t *handoff) {
    if (!handoff || !handoff->memory_map || !handoff->memory_descriptor_size) {
        return;
    }

    uint64_t offset = 0;
    uint32_t printed = 0;
    while (offset + handoff->memory_descriptor_size <= handoff->memory_map_size && printed < 16) {
        const efi_memory_descriptor_t *descriptor =
            (const efi_memory_descriptor_t *)(handoff->memory_map + offset);
        serial_write("CALDERA: map entry type = ");
        serial_hex32(descriptor->type);
        serial_write("CALDERA: map entry base = ");
        serial_hex64(descriptor->physical_start);
        serial_write("CALDERA: map entry pages = ");
        serial_hex64(descriptor->number_of_pages);
        offset += handoff->memory_descriptor_size;
        ++printed;
    }
}

static inline void io_out8(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void serial_init(void) {
    io_out8(0x3F8 + 1, 0x00);
    io_out8(0x3F8 + 3, 0x80);
    io_out8(0x3F8 + 0, 0x03);
    io_out8(0x3F8 + 1, 0x00);
    io_out8(0x3F8 + 3, 0x03);
    io_out8(0x3F8 + 2, 0xC7);
    io_out8(0x3F8 + 4, 0x0B);
}

static void serial_write(const char *text) {
    while (*text) {
        io_out8(0x3F8, (uint8_t)*text++);
    }
}

static void serial_hex32(uint32_t value) {
    const char *digits = "0123456789ABCDEF";
    serial_write("0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        io_out8(0x3F8, (uint8_t)digits[(value >> shift) & 0xF]);
    }
    serial_write("\r\n");
}

static void serial_hex64(uint64_t value) {
    const char *digits = "0123456789ABCDEF";
    serial_write("0x");
    for (int shift = 60; shift >= 0; shift -= 4) {
        io_out8(0x3F8, (uint8_t)digits[(value >> shift) & 0xF]);
    }
    serial_write("\r\n");
}

static uint32_t pixel(uint8_t red, uint8_t green, uint8_t blue, uint32_t format) {
    if (format == 0) {
        return ((uint32_t)blue << 16) | ((uint32_t)green << 8) | red;
    }
    return ((uint32_t)red << 16) | ((uint32_t)green << 8) | blue;
}

static void put_pixel(const caldera_handoff_t *handoff, int64_t x, int64_t y, uint32_t color) {
    if (!handoff->framebuffer_base || x < 0 || y < 0 ||
        (uint64_t)x >= handoff->width || (uint64_t)y >= handoff->height) {
        return;
    }

    uint32_t *framebuffer = (uint32_t *)(uint64_t)handoff->framebuffer_base;
    framebuffer[(uint64_t)y * handoff->pixels_per_scanline + (uint64_t)x] = color;
}

static void fill_rect(const caldera_handoff_t *handoff, int64_t left, int64_t top,
                      int64_t width, int64_t height, uint32_t color) {
    for (int64_t y = top; y < top + height; ++y) {
        for (int64_t x = left; x < left + width; ++x) {
            put_pixel(handoff, x, y, color);
        }
    }
}

static void draw_ring(const caldera_handoff_t *handoff, int64_t center_x, int64_t center_y,
                      int64_t radius, int64_t thickness, uint32_t color) {
    int64_t outer = radius * radius;
    int64_t inner_radius = radius - thickness;
    int64_t inner = inner_radius * inner_radius;
    for (int64_t y = -radius; y <= radius; ++y) {
        for (int64_t x = -radius; x <= radius; ++x) {
            int64_t distance = x * x + y * y;
            if (distance <= outer && distance >= inner) {
                put_pixel(handoff, center_x + x, center_y + y, color);
            }
        }
    }
}

static void draw_line(const caldera_handoff_t *handoff, int64_t left, int64_t top,
                      int64_t width, int64_t thickness, uint32_t color) {
    fill_rect(handoff, left, top, width, thickness, color);
}

static const uint8_t glyph_C[7] = {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
static const uint8_t glyph_A[7] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
static const uint8_t glyph_L[7] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
static const uint8_t glyph_D[7] = {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
static const uint8_t glyph_E[7] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
static const uint8_t glyph_R[7] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};

static const uint8_t *glyph(char letter) {
    switch (letter) {
        case 'C': return glyph_C;
        case 'A': return glyph_A;
        case 'L': return glyph_L;
        case 'D': return glyph_D;
        case 'E': return glyph_E;
        case 'R': return glyph_R;
        default: return 0;
    }
}

static void draw_text(const caldera_handoff_t *handoff, const char *text,
                      int64_t left, int64_t top, int64_t scale, uint32_t color) {
    int64_t cursor = left;
    while (*text) {
        const uint8_t *bitmap = glyph(*text++);
        if (!bitmap) {
            cursor += 6 * scale;
            continue;
        }
        for (int64_t row = 0; row < 7; ++row) {
            for (int64_t column = 0; column < 5; ++column) {
                if (bitmap[row] & (1 << (4 - column))) {
                    fill_rect(handoff, cursor + column * scale, top + row * scale,
                              scale, scale, color);
                }
            }
        }
        cursor += 7 * scale;
    }
}

void kernel_main(caldera_handoff_t *handoff) {
    serial_init();
    serial_write("CALDERA: kernel entered\r\n");
    if (handoff) {
        serial_write("CALDERA: GOP pixel format = ");
        serial_hex32(handoff->pixel_format);
        serial_write("CALDERA: memory map = ");
        serial_hex64(handoff->memory_map);
        serial_write("CALDERA: memory map size = ");
        serial_hex64(handoff->memory_map_size);
        serial_write("CALDERA: descriptor size = ");
        serial_hex64(handoff->memory_descriptor_size);
    }

    cpu_tables_init();
    serial_write("CALDERA: GDT and IDT loaded\r\n");
    debug_memory_map(handoff);

    uint64_t conventional_bytes = 0;
    uint64_t conventional_base = find_conventional_memory(handoff, &conventional_bytes);
    serial_write("CALDERA: conventional memory base = ");
    serial_hex64(conventional_base);
    serial_write("CALDERA: conventional memory size = ");
    serial_hex64(conventional_bytes);

    memory_init(handoff);
    void *page = physical_page_alloc();
    serial_write("CALDERA: page allocator first page = ");
    serial_hex64((uint64_t)page);
    if (page) {
        ((volatile uint8_t *)page)[0] = 0xCA;
        serial_write("CALDERA: page allocator write test = ");
        serial_hex32(((volatile uint8_t *)page)[0]);
    }

    timer_init();
    enable_interrupts();
    serial_write("CALDERA: PIT timer and IRQ0 enabled\r\n");

    if (handoff && handoff->framebuffer_base && handoff->width && handoff->height) {
        uint32_t obsidian = pixel(0x10, 0x12, 0x14, handoff->pixel_format);
        uint32_t basalt = pixel(0x25, 0x29, 0x2B, handoff->pixel_format);
        uint32_t ember = pixel(0xFF, 0x6A, 0x2A, handoff->pixel_format);
        uint32_t magma = pixel(0xFF, 0xB1, 0x4A, handoff->pixel_format);
        uint32_t fumarole = pixel(0xE9, 0xEC, 0xE8, handoff->pixel_format);

        fill_rect(handoff, 0, 0, handoff->width, handoff->height, obsidian);
        int64_t center_x = handoff->width / 2;
        int64_t center_y = handoff->height / 2 - 32;
        draw_ring(handoff, center_x, center_y, 126, 10, ember);
        draw_ring(handoff, center_x, center_y, 92, 3, basalt);
        fill_rect(handoff, center_x - 9, center_y - 9, 18, 18, magma);
        draw_line(handoff, center_x - 220, center_y + 170, 440, 3, ember);
        draw_text(handoff, "CALDERA", center_x - 108, center_y + 205, 6, fumarole);
    }

    serial_write("CALDERA: framebuffer proof rendered\r\n");
    while (scheduler_ticks < 10) {
        __asm__ volatile ("hlt");
    }
    serial_write("CALDERA: timer tick proof = ");
    serial_hex64(scheduler_ticks);
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
