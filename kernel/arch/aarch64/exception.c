#include "exception.h"

caldera_exception_action caldera_exception_decide(const caldera_exception_frame *frame, int fault_expected) {
    if (!frame) return CALDERA_EXC_HALT;
    if (frame->kind > 7 || (frame->kind & 3) != 0) return CALDERA_EXC_HALT; /* not synchronous-from-EL1 */
    uint64_t ec = (frame->esr >> 26) & 0x3F;
    if (ec == CALDERA_EC_BRK64 && (frame->esr & 0xFFFF) == CALDERA_BRK_SELFTEST_IMM) return CALDERA_EXC_SKIP;
    if (ec == CALDERA_EC_DATA_ABORT_SAME_EL && fault_expected == CALDERA_EXPECT_DATA_ABORT) return CALDERA_EXC_SKIP;
    if (ec == CALDERA_EC_INSN_ABORT_SAME_EL && fault_expected == CALDERA_EXPECT_INSN_ABORT) return CALDERA_EXC_RETURN_LR;
    return CALDERA_EXC_HALT;
}

caldera_fault_class caldera_fault_classify(uint64_t esr) {
    switch ((esr & 0x3F) >> 2) {
    case 1: return CALDERA_FAULT_TRANSLATION;  /* 0b0001LL */
    case 2: return CALDERA_FAULT_ACCESS_FLAG;  /* 0b0010LL */
    case 3: return CALDERA_FAULT_PERMISSION;   /* 0b0011LL */
    default: return CALDERA_FAULT_OTHER;
    }
}
