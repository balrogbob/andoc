// vs_lib.c - symbols for the version-script checks (item: global/local rules).
int PyInit_spam(void) { return 1; }
int spam_add(int a, int b) { return a + b; }
int keep_me(void) { return 2; }
int other_fn(void) { return 3; }
