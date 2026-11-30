#include "caldera.h"
/* A process that never makes a system call. It must not starve anyone. */
int main(uint64_t arg) { (void)arg; for (;;) { } }
