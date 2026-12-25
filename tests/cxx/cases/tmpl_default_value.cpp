// Default arguments of value parameters that look like types.
template<class C> using En = int;
template<class K, int = En<K>()> int a(K) { return 1; }
template<class K, int N = int()> int b(K) { return N; }
template<class K, int N = int(3)> int c(K) { return N; }
template<class K, int N = En<K>(4)> int d(K) { return N; }
int main() { return a(1) + b(2) + c(3) + d(4) - 8; }
