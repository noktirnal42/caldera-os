#include "libc.h"
int main(void) { char buf[128]; int64_t n = sys_getcwd(buf, sizeof buf); if (n < 0) { eprintf("pwd: error %d\n", (int)n); return 1; } printf("%s\n", buf); return 0; }
