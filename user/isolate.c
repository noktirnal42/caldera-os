#include "caldera.h"
/* Every instance must see its own copy of the same virtual addresses, however the scheduler interleaves them. */
volatile uint64_t secret = 0x1111222233334444ULL;    /* .data: initial value comes from the image */
volatile uint64_t zeroed;                             /* .bss: must start as zero */
int main(uint64_t arg) {
    if (secret != 0x1111222233334444ULL) return 1;
    if (zeroed != 0) return 2;
    secret = arg; zeroed = arg + 1;
    for (int i = 0; i < 30; ++i) {
        sys_yield();
        volatile uint64_t spin = 0; for (uint64_t k = 0; k < 20000; ++k) spin += k; /* give the tick a chance too */
        if (secret != arg || zeroed != arg + 1) return 3;
    }
    return 0;
}
