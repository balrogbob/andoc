/* Shared object doing long double arithmetic and conversions: on aarch64
 * these need the binary128 helpers from libandoc_rt.a. */
double f(double x) {
    long double y = x;
    y = y * 3 + 1;
    return (double)y;
}

int g(double x) {
    long double y = x;
    return (int)(y / 7);
}
