extern int _wctype __attribute__((visibility("hidden")));
int start(void) { return _wctype; }
