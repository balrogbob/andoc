// wk_main.c - weak reference to an archive member: must not pull it in.
extern int wfn(void) __attribute__((weak));
int main(void) { return wfn ? 1 : 0; }
