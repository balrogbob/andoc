// A pybind11 module for cxx.sh: exceptions through Python's frames and those of
// other modules, streams, threads. NAME is the module's.
#include <pybind11/functional.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace py = pybind11;

struct Own : std::runtime_error {
  int code;
  Own(int c) : std::runtime_error("own " + std::to_string(c)), code(c) {}
};
struct Guard {
  static int live;
  Guard() { ++live; }
  ~Guard() { --live; }
};
int Guard::live = 0;
static std::string global_text = "text that is too long for the small string of either library";

using Callback = std::function<int(int)>;

#define MODULE(name, m) PYBIND11_MODULE(name, m)
MODULE(NAME, m) {
  py::register_local_exception<Own>(m, "Own", PyExc_RuntimeError);
  m.def("call", [](Callback f, int x) {
    Guard g;
    std::string s = global_text;
    return f(x) + (int)s.size();
  });
  m.def("catches", [](Callback f) -> std::string {
    Guard g;
    try {
      f(1);
      return "nothing";
    } catch (py::error_already_set &e) {
      bool k = e.matches(PyExc_KeyError);
      std::string w = e.what();
      return std::string(k ? "KeyError " : "other ") + w.substr(0, w.find('\n'));
    } catch (const std::exception &e) {
      return std::string("std ") + e.what();
    } catch (...) {
      return "unknown";
    }
  });
  m.def("own", [](int c) -> int {
    Guard g;
    throw Own(c);
  });
  m.def("out_of_range", [] { return std::vector<int>(3).at(7); });
  m.def("rethrow", [](Callback f) {
    Guard g;
    try {
      return f(2);
    } catch (...) {
      std::rethrow_exception(std::current_exception());
    }
  });
  m.def("io", [](std::map<std::string, std::vector<double>> d) {
    std::ostringstream o;
    for (auto &[k, v] : d) {
      o << k << ':';
      for (double x : v)
        o << x << ' ';
    }
    return o.str();
  });
  m.def("threads", [] {
    std::mutex mu;
    int n = 0;
    std::vector<std::thread> t;
    for (int i = 0; i < 4; i++)
      t.emplace_back([&] {
        for (int j = 0; j < 1000; j++) {
          std::lock_guard<std::mutex> l(mu);
          try {
            throw Own(1);
          } catch (Own &e) {
            n += e.code;
          }
        }
      });
    for (auto &x : t)
      x.join();
    return n;
  });
  m.def("live", [] { return Guard::live; });
  m.def("print", [] { std::cout << "cout " << 1.5 << std::endl; });
  py::class_<Own>(m, "Obj", py::module_local()).def(py::init<int>()).def_readwrite("code", &Own::code);
}
