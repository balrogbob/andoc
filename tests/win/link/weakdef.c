// A DLL whose export list comes from a .def (with an alias) and --export-all-symbols.
#include "common.h"
int plain_a(void) { return 11; }
int plain_b(void) { return 22; }
static int hidden_fn(void) { return 33; }
int use_hidden(void) { return hidden_fn(); }
int data_var = 9;
