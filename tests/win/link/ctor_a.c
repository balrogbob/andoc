char order[16];
int norder;
static void add(char c) { order[norder++] = c; }
__attribute__((constructor(102))) static void b102(void) { add('B'); }
__attribute__((constructor)) static void d_a(void) { add('D'); }
__attribute__((constructor(101))) static void a101(void) { add('A'); }
