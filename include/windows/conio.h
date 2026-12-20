/* conio.h - unbuffered console input and output over ucrt. */
#ifndef _ANDOC_WIN_CONIO_H
#define _ANDOC_WIN_CONIO_H

#include "_mscrt.h"

#ifdef __cplusplus
extern "C" {
#endif

int _kbhit(void);
int _getch(void);
int _getche(void);
int _putch(int c);
int _ungetch(int c);
char *_cgets(char *buffer);
int _cputs(const char *str);

#ifdef __cplusplus
}
#endif

#endif
