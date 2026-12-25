enum class byte : unsigned char {};
enum U : short { a };
int main() {
  byte b = byte{1};
  byte c{3};
  U u{4};
  return (int)b + (int)c + u - 8 + (int)byte{b} - 1;
}
