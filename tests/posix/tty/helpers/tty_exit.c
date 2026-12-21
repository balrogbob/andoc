/* Exits at once with the status given as argv[1] (default 5). */
#include <stdlib.h>
int main(int argc, char **argv) { return argc > 1 ? atoi(argv[1]) : 5; }
