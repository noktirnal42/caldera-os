#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/arch/aarch64/exception.h"

static caldera_exception_frame make(uint64_t kind, uint64_t ec, uint64_t iss) {
    caldera_exception_frame f;
    memset(&f, 0, sizeof f);
    f.kind = kind;
    f.esr = (ec << 26) | iss;
    return f;
}

int main(void) {
    caldera_exception_frame f;
    assert(caldera_exception_decide(0, 0) == CALDERA_EXC_HALT);
    f = make(4, CALDERA_EC_BRK64, CALDERA_BRK_SELFTEST_IMM);
    assert(caldera_exception_decide(&f, 0) == CALDERA_EXC_SKIP);
    f = make(4, CALDERA_EC_BRK64, 0x43);
    assert(caldera_exception_decide(&f, 0) == CALDERA_EXC_HALT);
    f = make(4, CALDERA_EC_DATA_ABORT_SAME_EL, 0x04);
    assert(caldera_exception_decide(&f, 0) == CALDERA_EXC_HALT);   /* unannounced fault */
    assert(caldera_exception_decide(&f, 1) == CALDERA_EXC_SKIP);   /* announced fault */
    f = make(0, CALDERA_EC_DATA_ABORT_SAME_EL, 0x04);
    assert(caldera_exception_decide(&f, 1) == CALDERA_EXC_SKIP);   /* SP0 variant is still EL1 sync */
    f = make(5, CALDERA_EC_DATA_ABORT_SAME_EL, 0x04);
    assert(caldera_exception_decide(&f, 1) == CALDERA_EXC_HALT);   /* IRQ vector */
    f = make(8, CALDERA_EC_BRK64, CALDERA_BRK_SELFTEST_IMM);
    assert(caldera_exception_decide(&f, 1) == CALDERA_EXC_HALT);   /* from lower EL: no user mode yet */
    f = make(16, CALDERA_EC_BRK64, CALDERA_BRK_SELFTEST_IMM);
    assert(caldera_exception_decide(&f, 1) == CALDERA_EXC_HALT);   /* invalid vector index */
    f = make(4, CALDERA_EC_INSN_ABORT_SAME_EL, 0x0F);
    assert(caldera_exception_decide(&f, CALDERA_EXPECT_NONE) == CALDERA_EXC_HALT);
    assert(caldera_exception_decide(&f, CALDERA_EXPECT_DATA_ABORT) == CALDERA_EXC_HALT);
    assert(caldera_exception_decide(&f, CALDERA_EXPECT_INSN_ABORT) == CALDERA_EXC_RETURN_LR);
    f = make(4, CALDERA_EC_DATA_ABORT_SAME_EL, 0x0F);
    assert(caldera_exception_decide(&f, CALDERA_EXPECT_INSN_ABORT) == CALDERA_EXC_HALT); /* kinds are not interchangeable */
    f = make(9, CALDERA_EC_INSN_ABORT_SAME_EL, 0x0F);
    assert(caldera_exception_decide(&f, CALDERA_EXPECT_INSN_ABORT) == CALDERA_EXC_HALT); /* IRQ vector */
    assert(caldera_fault_classify(0x04) == CALDERA_FAULT_TRANSLATION && caldera_fault_classify(0x07) == CALDERA_FAULT_TRANSLATION);
    assert(caldera_fault_classify(0x09) == CALDERA_FAULT_ACCESS_FLAG);
    assert(caldera_fault_classify(0x0D) == CALDERA_FAULT_PERMISSION && caldera_fault_classify(0x0F) == CALDERA_FAULT_PERMISSION);
    assert(caldera_fault_classify(0x21) == CALDERA_FAULT_OTHER);  /* alignment fault */
    assert(caldera_fault_classify((0x25ULL << 26) | 0x0F) == CALDERA_FAULT_PERMISSION); /* upper ESR bits ignored */
    puts("exception policy tests passed");
    return 0;
}
