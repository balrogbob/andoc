#include <stdio.h>

double f(double x);
int g(double x);

int main(void) {
    static const double vals[] = {0.5, 1.0 / 3.0, 1e300, -2.5, 1e-310, 0.0, -0.0};
    int i;
    for (i = 0; i < 7; i++)
        printf("f(%.17g) = %.17g\n", vals[i], f(vals[i]));
    printf("g(100) = %d\n", g(100));
    printf("g(-1e10) = %d\n", g(-1e10));
    return 0;
}
