// <atomic>, <mutex>, <shared_mutex>, <condition_variable>, <thread>, <future>.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <test.h>

using namespace std::chrono_literals;

struct Three { char a, b, c, d; };

static void atomics() {
  std::atomic<int> i{5};
  CHECK(i.load() == 5 && ++i == 6 && i++ == 6 && --i == 6 && (i += 4) == 10 && (i -= 1) == 9);
  CHECK(i.fetch_or(6) == 9 && i == 15 && i.fetch_and(3) == 15 && (i ^= 1) == 2);
  int expected = 1;
  CHECK(!i.compare_exchange_strong(expected, 7) && expected == 2);
  CHECK(i.compare_exchange_strong(expected, 7) && i.exchange(8) == 7 && i == 8);
  volatile std::atomic<long> v{1};
  CHECK(v.fetch_add(1) == 1 && v.load() == 2);
  int array[10] = {};
  std::atomic<int*> p{array};
  CHECK(p.fetch_add(3) == array && p.load() == array + 3 && ++p == array + 4);
  CHECK((p -= 2) == array + 2 && p-- == array + 2);
  std::atomic<bool> flag{false};
  flag = true;
  CHECK(flag.load() && flag.is_lock_free());
  std::atomic<Three> t{Three{1, 2, 3, 0}};
  Three old = t.exchange(Three{4, 5, 6, 0});
  CHECK(old.c == 3 && t.load().a == 4);
  std::atomic<double> d{1.5};
  CHECK(d.exchange(2.5) == 1.5);
  std::atomic_flag f = ATOMIC_FLAG_INIT;
  CHECK(!f.test_and_set() && std::atomic_flag_test_and_set(&f));
  f.clear();
  CHECK(!f.test_and_set());
  std::atomic_size_t n{0};
  std::atomic_fetch_add(&n, 2);
  std::atomic_store(&n, std::atomic_load(&n) + 1);
  CHECK(n == 3);
  std::atomic_thread_fence(std::memory_order_seq_cst);
}

static void threads() {
  std::mutex m;
  std::recursive_mutex rm;
  std::atomic<int> a{0};
  int plain = 0, both = 0;
  std::once_flag once;
  int inits = 0;
  std::vector<std::thread> pool;
  for (int t = 0; t < 4; t++)
    pool.emplace_back([&](int count) {
      for (int i = 0; i < count; i++) {
        std::call_once(once, [&] { inits++; });
        {
          std::lock_guard<std::mutex> g(m);
          plain++;
        }
        {
          std::lock_guard g1(rm);
          std::lock_guard g2(rm);
          both++;
        }
        a.fetch_add(1, std::memory_order_relaxed);
      }
    }, 2000);
  for (auto& t : pool)
    t.join();
  CHECK(plain == 8000 && both == 8000 && a == 8000 && inits == 1);

  // Two locks taken in both orders.
  std::mutex x, y, z;
  int shared = 0;
  std::thread one([&] {
    for (int i = 0; i < 2000; i++) {
      std::scoped_lock l(x, y, z);
      shared++;
    }
  });
  for (int i = 0; i < 2000; i++) {
    std::unique_lock<std::mutex> lz(z, std::defer_lock), lx(x, std::defer_lock);
    std::lock(lz, lx);
    shared++;
  }
  one.join();
  CHECK(shared == 4000);
  x.lock();
  CHECK(std::try_lock(y, x, z) == 1);
  x.unlock();
  CHECK(std::try_lock(y, x, z) == -1);
  x.unlock();
  y.unlock();
  z.unlock();

  std::once_flag retry;
  CHECK_THROWS(std::call_once(retry, [] { throw 1; }), int);
  bool ran = false;
  std::call_once(retry, [&] { ran = true; });
  CHECK(ran);

  std::timed_mutex tm;
  tm.lock();
  std::atomic<bool> tried{false};   // on Windows 5 ms can take 15
  std::thread waiter([&] {
    CHECK(!tm.try_lock_for(5ms));
    CHECK(!tm.try_lock_until(std::chrono::steady_clock::now() + 5ms));
    tried = true;
    std::unique_lock<std::timed_mutex> l(tm, 10s);
    CHECK(l.owns_lock());
  });
  while (!tried)
    std::this_thread::sleep_for(1ms);
  std::this_thread::sleep_for(10ms);
  tm.unlock();
  waiter.join();

  std::shared_timed_mutex sm;
  {
    std::shared_lock a1(sm);
    std::shared_lock a2(sm, std::try_to_lock);
    CHECK(a1.owns_lock() && a2.owns_lock() && !sm.try_lock() && !sm.try_lock_for(1ms));
  }
  std::unique_lock w(sm);
  std::thread reader([&] { CHECK(!sm.try_lock_shared()); });
  reader.join();

  std::thread none;
  CHECK(!none.joinable() && none.get_id() == std::thread::id());
  CHECK_THROWS(none.join(), std::system_error);
  std::thread::id self = std::this_thread::get_id(), other;
  std::thread moved([&] { other = std::this_thread::get_id(); });
  std::thread target = std::move(moved);
  CHECK(!moved.joinable() && target.joinable());
  std::thread::id seen = target.get_id();
  target.join();
  CHECK(other == seen && other != self && std::thread::hardware_concurrency() > 0);
  std::thread gone([p = std::make_unique<int>(1)] {});
  gone.detach();
  CHECK(!gone.joinable());
  unsigned long long uid = std::hash<std::thread::id>()(self);
  (void)uid;
}

static void conditions() {
  std::mutex m;
  std::condition_variable cv;
  std::vector<int> queue;
  bool done = false;
  long sum = 0;
  std::thread consumer([&] {
    std::unique_lock<std::mutex> l(m);
    for (;;) {
      cv.wait(l, [&] { return !queue.empty() || done; });
      if (queue.empty())
        break;
      sum += queue.back();
      queue.pop_back();
    }
  });
  for (int i = 1; i <= 100; i++) {
    std::lock_guard<std::mutex> g(m);
    queue.push_back(i);
    cv.notify_one();
  }
  {
    std::lock_guard<std::mutex> g(m);
    done = true;
  }
  cv.notify_all();
  consumer.join();
  CHECK(sum == 5050);
  std::unique_lock<std::mutex> l(m);
  auto start = std::chrono::steady_clock::now();
  CHECK(cv.wait_for(l, 10ms) == std::cv_status::timeout ||
        std::chrono::steady_clock::now() - start < 10ms);
  CHECK(!cv.wait_for(l, 5ms, [] { return false; }));
  CHECK(!cv.wait_until(l, std::chrono::system_clock::now() + 5ms, [] { return false; }));
  CHECK(cv.wait_until(l, std::chrono::system_clock::now() + 5ms, [] { return true; }));
  l.unlock();

  std::condition_variable_any any;
  std::shared_mutex sm;
  int ready = 0;
  std::thread w([&] {
    std::shared_lock s(sm);
    any.wait(s, [&] { return ready == 1; });
  });
  {
    std::lock_guard g(sm);
    ready = 1;
  }
  any.notify_all();
  w.join();
}

static void futures() {
  std::promise<int> p;
  std::future<int> f = p.get_future();
  CHECK(f.valid() && f.wait_for(1ms) == std::future_status::timeout);
  std::thread t([&] { p.set_value(42); });
  CHECK(f.get() == 42 && !f.valid());
  t.join();
  CHECK_THROWS(p.set_value(1), std::future_error);
  CHECK_THROWS(p.get_future(), std::future_error);
  CHECK_THROWS(f.get(), std::future_error);

  std::promise<std::string> broken;
  auto bf = broken.get_future();
  broken = std::promise<std::string>();
  try {
    bf.get();
    CHECK(false);
  } catch (const std::future_error& e) {
    CHECK(e.code() == std::future_errc::broken_promise);
    std::printf("%s\n", e.code().category().name());
  }

  std::promise<void> pv;
  std::shared_future<void> sv = pv.get_future().share(), sv2 = sv;
  pv.set_exception(std::make_exception_ptr(std::runtime_error("boom")));
  CHECK_THROWS(sv.get(), std::runtime_error);
  CHECK_THROWS(sv2.get(), std::runtime_error);
  int target = 3;
  std::promise<int&> pr;
  pr.set_value(target);
  CHECK(&pr.get_future().get() == &target);

  auto a = std::async(std::launch::async, [](int x, std::unique_ptr<int> y) { return x + *y; },
                      2, std::make_unique<int>(3));
  CHECK(a.get() == 5);
  bool ran = false;
  auto d = std::async(std::launch::deferred, [&] { ran = true; return std::string("later"); });
  CHECK(!ran && d.wait_for(0s) == std::future_status::deferred);
  CHECK(d.get() == "later" && ran);
  CHECK_THROWS(std::async([] { throw std::logic_error("x"); }).get(), std::logic_error);
  std::atomic<bool> finished{false};
  {
    auto joined = std::async(std::launch::async, [&] {
      std::this_thread::sleep_for(10ms);
      finished = true;
    });
  }
  CHECK(finished.load());
  std::future<Counted> c = std::async(std::launch::async, [] { return Counted(7); });
  CHECK(c.get().v == 7);

  std::packaged_task<int(int, int)> task([](int x, int y) { return x * y; });
  auto tf = task.get_future();
  task(6, 7);
  CHECK(tf.get() == 42);
  CHECK_THROWS(task(1, 1), std::future_error);
  task.reset();
  auto tf2 = task.get_future();
  std::thread run(std::move(task), 2, 3);
  run.join();
  CHECK(tf2.get() == 6 && !task.valid());
  std::packaged_task<void(MoveOnly)> moveonly([m = MoveOnly(1)](MoveOnly x) { CHECK(x.v); });
  moveonly(MoveOnly(2));
}

static void shared_pointers() {
  auto a = std::make_shared<int>(1), b = std::make_shared<int>(2);
  std::shared_ptr<int> p = a;
  CHECK(std::atomic_load(&p) == a && !std::atomic_is_lock_free(&p));
  std::atomic_store(&p, b);
  CHECK(a.use_count() == 1 && b.use_count() == 2);
  auto e = a;
  CHECK(!std::atomic_compare_exchange_strong(&p, &e, a) && e == b);
  CHECK(std::atomic_compare_exchange_weak_explicit(&p, &e, a, std::memory_order_acq_rel, std::memory_order_relaxed));
  CHECK(p == a && std::atomic_exchange(&p, b) == a);
  CHECK(std::atomic_load_explicit(&p, std::memory_order_acquire) == b);
  std::shared_ptr<int> sum = std::make_shared<int>(0);
  std::vector<std::thread> ts;
  for (int i = 0; i < 4; i++)
    ts.emplace_back([&] {
      for (int k = 0; k < 500; k++) {
        auto old = std::atomic_load(&sum);
        while (!std::atomic_compare_exchange_weak(&sum, &old, std::make_shared<int>(*old + 1))) {}
      }
    });
  for (auto& t : ts) t.join();
  CHECK(*sum == 2000 && sum.use_count() == 1);
}

int main() {
  atomics();
  shared_pointers();
  threads();
  conditions();
  futures();
  std::printf("threads ok\n");
}
