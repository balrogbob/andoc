#ifdef __ASSEMBLER__
# define FUNC(name) .globl name; .type name, @function; .p2align 4; name:
# define END(name) .size name, . - name
#else
int sum(const int *p, int n);
double scale(double x);
int call_back(int (*f)(int), int x);
int table_jump(int i);
int get_tls(void);
int count(void);
extern const char message[];
extern int counter;
#endif
#define FACTOR 3
