// <type_traits> and <limits>.
#include <cfloat>
#include <climits>
#include <limits>
#include <type_traits>
#include <test.h>

struct Empty {};
struct Poly { virtual ~Poly() {} };
struct Abstract { virtual void f() = 0; };
struct Derived : Empty {};
struct Final final {};
struct NoDefault { NoDefault(int) {} };
struct Throwing { Throwing(const Throwing&) {} Throwing(Throwing&&) noexcept(false) {} };
struct Deleted { ~Deleted() = delete; };
struct M { int x; int f(int) { return 0; } };
enum E : short { e };
enum class S { s };
union U { int a; float b; };
struct Cvt { operator int() const; };

template<class T> void print() {
  std::printf("%d%d%d%d%d%d%d%d%d%d%d%d%d%d\n", std::is_void_v<T>, std::is_integral_v<T>,
              std::is_floating_point_v<T>, std::is_array_v<T>, std::is_pointer_v<T>,
              std::is_reference_v<T>, std::is_member_pointer_v<T>, std::is_enum_v<T>,
              std::is_union_v<T>, std::is_class_v<T>, std::is_function_v<T>,
              std::is_arithmetic_v<T>, std::is_scalar_v<T>, std::is_object_v<T>);
  std::printf("%d%d%d%d%d%d%d%d\n", std::is_default_constructible_v<T>,
              std::is_copy_constructible_v<T>, std::is_move_constructible_v<T>,
              std::is_copy_assignable_v<T>, std::is_destructible_v<T>,
              std::is_trivially_destructible_v<T>, std::is_nothrow_move_constructible_v<T>,
              std::is_trivially_copy_constructible_v<T>);
}

template<class T, class = void> struct has_type : std::false_type {};
template<class T> struct has_type<T, std::void_t<typename T::type>> : std::true_type {};

int main() {
  print<void>();
  print<const void>();
  print<bool>();
  print<const long long>();
  print<double>();
  print<int[]>();
  print<int[3]>();
  print<int*>();
  print<int&>();
  print<int&&>();
  print<int M::*>();
  print<int (M::*)(int)>();
  print<E>();
  print<S>();
  print<U>();
  print<Empty>();
  print<Poly>();
  print<Abstract>();
  print<NoDefault>();
  print<Throwing>();
  print<Deleted>();
  print<int(int)>();
  print<std::nullptr_t>();

  static_assert(std::is_same_v<std::remove_cv_t<const volatile int>, int>);
  static_assert(std::is_same_v<std::remove_reference_t<int&&>, int>);
  static_assert(std::is_same_v<std::add_pointer_t<int&>, int*>);
  static_assert(std::is_same_v<std::add_lvalue_reference_t<void>, void>);
  static_assert(std::is_same_v<std::decay_t<const int (&)[2]>, const int*>);
  static_assert(std::is_same_v<std::decay_t<int(int)>, int (*)(int)>);
  static_assert(std::is_same_v<std::make_unsigned_t<const char>, const unsigned char>);
  static_assert(std::is_same_v<std::make_signed_t<unsigned long>, long>);
  static_assert(std::is_same_v<std::make_signed_t<E>, short>);
  static_assert(std::is_same_v<std::underlying_type_t<E>, short>);
  static_assert(std::is_same_v<std::common_type_t<char, short>, int>);
  static_assert(std::is_same_v<std::common_type_t<int, long, double>, double>);
  static_assert(std::is_same_v<std::common_type_t<const int&>, int>);
  static_assert(!has_type<std::common_type<int, Empty>>::value);
  static_assert(!has_type<std::underlying_type<int>>::value);
  static_assert(std::is_same_v<std::conditional_t<false, int, char>, char>);
  static_assert(std::is_signed_v<int> && !std::is_signed_v<unsigned> && !std::is_signed_v<E>);
  static_assert(std::is_unsigned_v<bool> && std::is_empty_v<Derived> && std::is_final_v<Final>);
  static_assert(std::is_polymorphic_v<Poly> && std::is_abstract_v<Abstract>);
  static_assert(std::is_base_of_v<Empty, Derived> && !std::is_base_of_v<Derived, Empty>);
  static_assert(std::is_convertible_v<Cvt, long> && !std::is_convertible_v<int*, int>);
  static_assert(std::is_trivially_copyable_v<U> && !std::is_trivially_copyable_v<Poly>);
  static_assert(std::is_constructible_v<NoDefault, short>);
  static_assert(std::is_assignable_v<int&, double> && !std::is_assignable_v<int, int>);
  static_assert(std::rank_v<int[2][3]> == 2 && std::extent_v<int[2][3], 1> == 3);
  static_assert(std::is_same_v<std::remove_all_extents_t<int[2][3]>, int>);
  static_assert(std::conjunction_v<std::true_type, std::is_void<void>>);
  static_assert(!std::disjunction_v<std::false_type, std::false_type>);
  static_assert(std::negation_v<std::false_type>);
  static_assert(std::is_swappable_v<int> && !std::is_swappable_v<const int>);
  static_assert(std::is_nothrow_swappable_v<int[3]> && !std::is_swappable_v<Deleted[1]>);
  static_assert(std::is_invocable_v<int (M::*)(int), M&, int>);
  static_assert(std::is_invocable_v<int M::*, M*> && !std::is_invocable_v<int, int>);
  static_assert(std::is_invocable_r_v<long, int (*)()>);
  static_assert(std::is_invocable_r_v<void, int (*)()>);
  static_assert(!std::is_invocable_r_v<int*, int (*)()>);
  static_assert(std::is_same_v<std::invoke_result_t<int M::*, M&>, int&>);
  static_assert(!has_type<std::invoke_result<int, int>>::value);
  static_assert(sizeof(std::aligned_storage_t<10, 8>) == 16);
  static_assert(std::has_unique_object_representations_v<int>);
  static_assert(std::integral_constant<int, 3>() == 3);

  using I = std::numeric_limits<int>;
  using D = std::numeric_limits<double>;
  using F = std::numeric_limits<float>;
  using LD = std::numeric_limits<long double>;
  static_assert(I::max() == 2147483647 && I::min() == -I::max() - 1 && I::digits == 31);
  static_assert(std::numeric_limits<unsigned char>::max() == 255);
  static_assert(std::numeric_limits<const bool>::digits == 1);
  std::printf("%d %d %d %d\n", I::digits10, std::numeric_limits<long long>::digits10,
              std::numeric_limits<unsigned short>::digits10, std::numeric_limits<char>::is_signed == (CHAR_MIN < 0));
  std::printf("%d %d %d %d %g %g %g %g\n", D::digits, D::digits10, D::max_digits10,
              D::max_exponent, D::max(), D::lowest(), D::epsilon(), D::denorm_min());
  static_assert(LD::max_digits10 == (LDBL_MANT_DIG == 113 ? 36 : LDBL_MANT_DIG == 64 ? 21 : 17));
  std::printf("%d %g %g %g\n", F::max_digits10, double(F::min()),
              double(F::infinity()), double(F::quiet_NaN()));
  CHECK(!std::numeric_limits<Empty>::is_specialized);
}

enum Narrow : short { narrow };
static_assert(std::is_same<std::underlying_type<Narrow>::type, short>::value, "");
static_assert(std::is_same<std::underlying_type<const Narrow>::type, short>::value, "");
