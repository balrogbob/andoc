extern char order[16];
extern int norder;
static void add(char c) { order[norder++] = c; }
__attribute__((constructor)) static void e_b(void) { add('E'); }
__attribute__((constructor(103))) static void c103(void) { add('C'); }
