/* ifunc_a.c - a GNU IFUNC symbol: pick() is resolved at load time by
 * resolve_pick(). Used by test_elf.c to check that STT_GNU_IFUNC survives
 * elf_read_object / elf_write_object. */
static int impl_default(void) { return 1; }
static int impl_fast(void) { return 2; }

static int (*resolve_pick(void))(void) { return impl_default; }

int pick(void) __attribute__((ifunc("resolve_pick")));
