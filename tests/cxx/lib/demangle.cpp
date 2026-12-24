// abi::__cxa_demangle: the names of types and symbols, its buffer and its
// status codes.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <map>
#include <string>
#include <typeinfo>
#include <vector>
#include <test.h>

namespace shapes {
template<class T, int N> struct Box {};
struct Circle {
  void draw(int) const {}
};
}

static void show(const char* mangled) {
  int status = 1;
  char* s = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);
  std::printf("%d %s\n", status, s ? s : "-");
  std::free(s);
}

int main() {
  int local = 0;
  auto lambda = [&](char) { return local; };
  show(typeid(int).name());
  show(typeid(const char* const*).name());
  show(typeid(int (&)[2][3]).name());
  show(typeid(shapes::Box<unsigned long, -3>).name());
  show(typeid(void (shapes::Circle::*)(int) const).name());
  show(typeid(int (*(*)(double))[4]).name());
  show(typeid(lambda).name());

  static const char* const names[] = {
      // Functions, members, templates and special names.
      "_Z3foov", "_ZN6shapes6Circle4drawEi", "_ZNK6shapes6Circle4drawEi",
      "_ZN6shapes3BoxIiLi4EEC2ERKS1_", "_ZN6shapes3BoxIiLi4EED0Ev", "_ZplRKN1a1BES2_",
      "_ZlsRSoRK1A", "_ZN1AcviEv", "_ZN1AcvT_IiEEv", "_Z3maxIiET_S0_S0_", "_Z1fIJidEEvDpT_",
      "_Z1fIJEEvDpT_", "_Z1fPFvRiEPA3_c", "_Z1gIiEPFvvEv", "_ZTVN6shapes6CircleE",
      "_ZTIi", "_ZTSPKc", "_ZGVZ4mainE5value", "_ZZ4mainENKUlcE_clEc", "_ZThn8_N1A1fEv",
      "_ZN12_GLOBAL__N_11xE", "_ZN1a1bB5cxx11Ev", "_Z1fv.cold", "_Z1fi.constprop.0.isra.1",
      "_Z1fIXplLi1ELi2EEEvv", "_Z1fIiEDTplfp_fp_ET_", "_ZSt7forwardIRiEOT_RNSt16remove_referenceIS1_E4typeE",
      "_ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE6appendEPKc", "_ZNSsC1Ev",
      "_ZNSo3putEc", "i", "PKc", "St6vectorIPFivESaIS1_EE",
      // Not names.
      "", "_Z", "_Z3fo", "_ZN1a", "hello", "_Z1fIT_EvT_", "_Z1fS_", "main"};
  for (const char* n : names)
    show(n);

  // The caller's buffer is used if it is large enough, and replaced if not.
  std::size_t size = 4;
  char* buf = static_cast<char*>(std::malloc(size));
  int status = 1;
  buf = abi::__cxa_demangle("_ZN6shapes6Circle4drawEi", buf, &size, &status);
  CHECK(status == 0 && size > std::strlen(buf) &&
        std::strcmp(buf, "shapes::Circle::draw(int)") == 0);
  char* same = abi::__cxa_demangle("_Z1fv", buf, &size, &status);
  CHECK(status == 0 && same == buf && std::strcmp(buf, "f()") == 0);
  CHECK(!abi::__cxa_demangle("_Z", buf, &size, &status) && status == -2);
  CHECK(!abi::__cxa_demangle(nullptr, nullptr, nullptr, &status) && status == -3);
  CHECK(!abi::__cxa_demangle("i", buf, nullptr, &status) && status == -3);
  std::free(buf);

  // Deeply nested input is refused.
  std::string deep = "_Z1f" + std::string(100000, 'P') + "i";
  CHECK(!abi::__cxa_demangle(deep.c_str(), nullptr, nullptr, &status) && status == -2);
  std::puts("ok");
}
