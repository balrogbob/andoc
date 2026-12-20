/* arrays.c - stands in for the linker's .init_array/.fini_array symbols in
 * the gcc-based test link (LINK defines them for andoc). The asm places two
 * initializers and two finalizers, in order, between the start and end labels. */
#include <stdio.h>

/* mingw's gcc calls __main at the start of main(); andoc does not, and the
 * runtime has no constructors to run this way, so it is a no-op here. */
void __main(void) {}

void init_a(void) { printf("init a\n"); }
void init_b(void) { printf("init b\n"); }
void fini_a(void) { printf("fini a\n"); }
void fini_b(void) { printf("fini b\n"); }

__asm__(
    ".section .data\n"
    ".globl __init_array_start\n"
    "__init_array_start:\n"
    ".quad init_a\n"
    ".quad init_b\n"
    ".globl __init_array_end\n"
    "__init_array_end:\n"
    ".globl __fini_array_start\n"
    "__fini_array_start:\n"
    ".quad fini_a\n"
    ".quad fini_b\n"
    ".globl __fini_array_end\n"
    "__fini_array_end:\n"
    ".text\n");
