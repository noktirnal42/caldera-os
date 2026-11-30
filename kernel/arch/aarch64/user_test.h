#ifndef CALDERA_ARM64_USER_TEST_H
#define CALDERA_ARM64_USER_TEST_H
#include "pmm.h"
typedef struct { UINT64 scenarios_run, scenarios_ok, faults_contained, preemptions, ticks, mask; } caldera_user_report;
/* Runs real EL0 programs: a client/server pair over capability-gated channels, eleven misbehaving
 * programs, address-space isolation between concurrent instances, and a CPU hog that must be preempted.
 * Returns 1 if every scenario behaved as required. Needs the kernel page tables and scheduler. */
int caldera_user_test(caldera_pmm *pmm, caldera_user_report *report);
#endif
