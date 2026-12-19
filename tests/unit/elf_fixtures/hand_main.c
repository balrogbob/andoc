// hand_main.c - driver for the hand-built object in test_elf.c.
// Expected output: "142 142 5 hello 7 0"
#include <stdio.h>

int magic = 100;
extern int answer(void);
extern int (*fnptr)(void);
extern int bssvar;
extern const char msg[];
extern int dval;
extern int cvar;

int main(void) {
  bssvar = 5;
  printf("%d %d %d %s %d %d\n", answer(), fnptr(), bssvar, msg, dval, cvar);
  return 0;
}
