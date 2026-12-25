/* runtime.h - what the generated test files and runtime.c share. */
#define SLOTS 5
#define OUT_SIZE 128

typedef struct {
  const char *name;
  void (*fn)(const unsigned char *in, unsigned char *out, unsigned row);
  const char *kinds; /* a letter for each slot of the input */
  int rows;
  int nan; /* size of the elements where any NaN will do, or 0 */
} Test;

typedef struct {
  const Test *ref, *test;
} Tables;
