// tls_lib.c - initial-exec TLS in a shared object (aarch64 test).
__thread int tv_ie = 11;
__thread long tv_ie2[2] = {5, 6};
int get_ie(void) { return tv_ie + (int)tv_ie2[1]; }
void set_ie(int v) { tv_ie = v; }
