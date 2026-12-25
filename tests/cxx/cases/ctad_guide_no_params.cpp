template <class T = int> struct z {
  T t;
  z() : t(3) {}
  z(T) {}
};
z() -> z<short>;
z(int) -> z<long>;
int main() {
  z a;
  z b(1);
  return sizeof(a) + sizeof(b) - 10;
}
