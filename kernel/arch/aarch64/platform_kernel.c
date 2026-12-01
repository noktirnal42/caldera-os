#include "platform_kernel.h"
static caldera_plat_cfg cfg = { 2, 0x08000000ULL, 0x08010000ULL, 0, 0, 0x09000000ULL, 33, 30, 0, 0 };
const caldera_plat_cfg *caldera_plat(void) { return &cfg; }
void caldera_plat_init(const CALDERA_HANDOFF *h) {
    if (!h || h->PlatMagic != CALDERA_PLAT_MAGIC) return;                                   /* an older loader never wrote these fields */
    cfg.source = h->PlatSource & 3;
    if ((h->PlatHave & 1) && (h->GicVersion == 2 || h->GicVersion == 3) && h->GicdBase) {
        if ((h->GicVersion == 2 && h->GiccBase) || (h->GicVersion == 3 && h->GicrBase && h->GicrSize)) {
            cfg.gic_version = h->GicVersion; cfg.gicd = h->GicdBase; cfg.gicc = h->GicVersion == 2 ? h->GiccBase : 0;
            cfg.gicr = h->GicVersion == 3 ? h->GicrBase : 0; cfg.gicr_size = h->GicVersion == 3 ? h->GicrSize : 0; cfg.from_firmware |= 1;
        }
    }
    if ((h->PlatHave & 2) && h->UartKind == 1 && h->UartBase) { cfg.uart = h->UartBase; if (h->UartIntid >= 32 && h->UartIntid < 256) cfg.uart_intid = h->UartIntid; cfg.from_firmware |= 2; }
    if ((h->PlatHave & 4) && h->TimerIntid >= 16 && h->TimerIntid < 32) { cfg.timer_intid = h->TimerIntid; cfg.from_firmware |= 4; }
}
