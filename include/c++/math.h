// <math.h> for C++: the C header, plus the overloads.
#ifdef __AC_C_MATH   // see <cmath>
#include_next <math.h>
#elif !defined(_AC_MATH_H)
#define _AC_MATH_H

#ifdef __cplusplus
#include <cmath>
using std::abs; using std::fpclassify; using std::isfinite; using std::isinf; using std::isnan;
using std::isnormal; using std::signbit; using std::isgreater; using std::isgreaterequal;
using std::isless; using std::islessequal; using std::islessgreater; using std::isunordered;
using std::acos; using std::asin; using std::atan; using std::cos; using std::sin;
using std::tan; using std::acosh; using std::asinh; using std::atanh; using std::cosh;
using std::sinh; using std::tanh; using std::exp; using std::exp2; using std::expm1;
using std::log; using std::log10; using std::log1p; using std::log2; using std::logb;
using std::cbrt; using std::sqrt; using std::erf; using std::erfc; using std::lgamma;
using std::tgamma; using std::ceil; using std::floor; using std::nearbyint; using std::rint;
using std::round; using std::trunc; using std::atan2; using std::pow; using std::hypot;
using std::fmod; using std::remainder; using std::copysign; using std::nextafter;
using std::fdim; using std::fmax; using std::fmin; using std::fabs; using std::frexp;
using std::ldexp; using std::modf; using std::scalbn; using std::scalbln; using std::ilogb;
using std::lrint; using std::llrint; using std::lround; using std::llround; using std::nan;
using std::nexttoward; using std::remquo; using std::fma;
#else
#include_next <math.h>
#endif

#endif
