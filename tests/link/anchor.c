// anchor.c - references the archive member so that it gets pulled in.
int lib_run(void);

int anchor(void) { return lib_run(); }
