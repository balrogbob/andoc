/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* malloc.h */
#ifndef _MALLOC_H
#define _MALLOC_H 1
#include <stdlib.h>
__BEGIN_DECLS
size_t malloc_usable_size(void *);
struct mallinfo {
  int arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
struct mallinfo mallinfo(void);
int malloc_trim(size_t);
int mallopt(int, int);
__END_DECLS
#endif
