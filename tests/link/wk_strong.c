// wk_strong.c - strong reference: pulls the archive member in.
extern int wfn(void);
int main(void) { return wfn() == 5 ? 0 : 1; }
