/* ctors.c - the andoc-built counterpart of arrays.c: two constructors and two
 * destructors, which the PE linker gathers into .init_array/.fini_array and
 * crt0 runs (destructors in reverse order). */
#include <stdio.h>

/* Unbuffered stdout, so a crash still shows how far the program got. */
__attribute__((constructor(100))) static void unbuffer(void) { setvbuf(stdout, NULL, _IONBF, 0); }

__attribute__((constructor(101))) static void init_a(void) { printf("init a\n"); }
__attribute__((constructor(102))) static void init_b(void) { printf("init b\n"); }
__attribute__((destructor(101))) static void fini_a(void) { printf("fini a\n"); }
__attribute__((destructor(102))) static void fini_b(void) { printf("fini b\n"); }
