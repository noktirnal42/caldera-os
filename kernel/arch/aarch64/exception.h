#ifndef CALDERA_ARM64_EXCEPTION_H
#define CALDERA_ARM64_EXCEPTION_H
#include <stddef.h>
#include <stdint.h>

/* Saved on the kernel stack by every EL1 vector. entry.S hardcodes these offsets. */
typedef struct {
    uint64_t x[31];   /* x0..x30, offset 0 */
    uint64_t sp_el0;  /* 248 */
    uint64_t elr;     /* 256 */
    uint64_t spsr;    /* 264 */
    uint64_t esr;     /* 272 */
    uint64_t far;     /* 280 */
    uint64_t kind;    /* 288: vector index 0..15 */
    uint64_t pad;     /* 296: keeps SP 16-byte aligned */
} caldera_exception_frame;

#define CALDERA_FRAME_SIZE 304
_Static_assert(sizeof(caldera_exception_frame) == CALDERA_FRAME_SIZE, "frame size");
_Static_assert(offsetof(caldera_exception_frame, sp_el0) == 248, "sp_el0 offset");
_Static_assert(offsetof(caldera_exception_frame, elr) == 256, "elr offset");
_Static_assert(offsetof(caldera_exception_frame, spsr) == 264, "spsr offset");
_Static_assert(offsetof(caldera_exception_frame, esr) == 272, "esr offset");
_Static_assert(offsetof(caldera_exception_frame, far) == 280, "far offset");
_Static_assert(offsetof(caldera_exception_frame, kind) == 288, "kind offset");

#define CALDERA_EC_DATA_ABORT_SAME_EL 0x25
#define CALDERA_EC_INSN_ABORT_SAME_EL 0x21
#define CALDERA_EC_BRK64 0x3C
#define CALDERA_BRK_SELFTEST_IMM 0x42

typedef enum {
    CALDERA_EXC_HALT = 0,   /* unrecoverable: report and stop */
    CALDERA_EXC_SKIP = 1,   /* resume at the instruction after the faulting one */
    CALDERA_EXC_RETURN_LR = 2 /* resume at x30: the faulting call "returns" (instruction fetch aborts) */
} caldera_exception_action;

/* What the kernel announced it was about to fault on (passed to caldera_exception_decide). */
#define CALDERA_EXPECT_NONE 0
#define CALDERA_EXPECT_DATA_ABORT 1
#define CALDERA_EXPECT_INSN_ABORT 2

typedef enum { CALDERA_FAULT_OTHER = 0, CALDERA_FAULT_TRANSLATION, CALDERA_FAULT_ACCESS_FLAG, CALDERA_FAULT_PERMISSION } caldera_fault_class;
/* Classify the fault status code in an abort ESR (data and instruction aborts share the encoding). */
caldera_fault_class caldera_fault_classify(uint64_t esr);

/* Pure policy: only synchronous exceptions taken from EL1 can be recovered, and only
 * the self-test breakpoint, or a data/instruction abort the kernel announced in advance. */
caldera_exception_action caldera_exception_decide(const caldera_exception_frame *frame, int fault_expected);

/* Returns 1 when every register survived a recoverable exception; implemented in entry.S. */
int caldera_exception_selftest(void);
#endif
