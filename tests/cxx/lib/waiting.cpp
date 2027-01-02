// atomic::wait, atomic_ref, <semaphore>, <latch>, <barrier>, <stop_token>, jthread.
// std: c++20
// needs: concepts
#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <latch>
#include <mutex>
#include <optional>
#include <semaphore>
#include <stop_token>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

int main() {
  std::atomic<int> turn = 0;
  long total = 0;
  {
    std::vector<std::jthread> t;
    for (int k = 0; k < 4; k++)
      t.emplace_back([&, k] {
        for (int i = 0; i < 200; i++) {
          for (int now; (now = turn.load()) % 4 != k;)
            turn.wait(now);
          total++;
          turn.fetch_add(1);
          turn.notify_all();
        }
      });
  }
  printf("%ld %d\n", total, turn.load());

  std::counting_semaphore<8> sem(0);
  std::binary_semaphore done(0);
  std::atomic_flag flag;
  std::thread consumer([&] {
    for (int i = 0; i < 1000; i++)
      sem.acquire();
    done.release();
    flag.wait(false);
  });
  for (int i = 0; i < 500; i++)
    sem.release(2);
  done.acquire();
  flag.test_and_set();
  flag.notify_one();
  consumer.join();
  printf("%d %d %d\n", sem.try_acquire(), flag.test(), sem.try_acquire_for(5ms));
  auto start = std::chrono::steady_clock::now();
  printf("%d\n", sem.try_acquire_until(std::chrono::system_clock::now() + 20ms));
  printf("%d\n", std::chrono::steady_clock::now() - start >= 15ms);

  std::latch ready(3);
  std::atomic<int> arrived = 0;
  int phases = 0;
  std::barrier sync(3, [&]() noexcept { phases++; });
  {
    std::vector<std::jthread> t;
    for (int k = 0; k < 3; k++)
      t.emplace_back([&, k] {
        arrived++;
        ready.arrive_and_wait();
        for (int i = 0; i < 50 + 10 * (k != 2); i++)
          sync.arrive_and_wait();
        if (k == 2)
          sync.arrive_and_drop();
        else
          sync.arrive_and_wait();
      });
    ready.wait();
    printf("%d %d\n", arrived.load(), ready.try_wait());
  }
  printf("%d\n", phases);

  std::jthread loop([](std::stop_token s, int* n) {
    while (!s.stop_requested())
      ++*n, std::this_thread::yield();
    *n = -1;
  }, &phases);
  printf("%d\n", loop.request_stop());
  printf("%d\n", loop.request_stop());
  loop.join();
  printf("%d\n", phases);

  std::stop_source src;
  std::stop_token tok = src.get_token();
  int ran = 0;
  std::optional<std::stop_callback<std::function<void()>>> self;
  {
    std::stop_callback gone(tok, [&] { ran += 100; });
    std::stop_callback kept(tok, [&] { ran++; });
    self.emplace(tok, [&] { ran += 10; self.reset(); });
    printf("%d %d\n", tok.stop_possible(), tok.stop_requested());
  }
  std::stop_callback kept(tok, [&] { ran++; });
  printf("%d\n", src.request_stop());
  std::stop_callback late(tok, [&] { ran += 1000; });
  printf("%d %d %d\n", ran, tok.stop_requested(), self.has_value());
  printf("%d %d\n", std::stop_token().stop_possible(), std::stop_source(std::nostopstate).request_stop());

  std::condition_variable_any cv;
  std::mutex m;
  bool go = false;
  std::jthread waiter([&](std::stop_token s) {
    std::unique_lock l(m);
    bool first = cv.wait(l, s, [&] { return go; });
    bool second = cv.wait_for(l, s, 1ms, [&] { return !go; });
    bool third = cv.wait(l, s, [&] { return !go; });
    printf("%d %d %d\n", first, second, third);
  });
  {
    std::lock_guard l(m);
    go = true;
  }
  cv.notify_one();
  std::this_thread::sleep_for(5ms);
  waiter.request_stop();
  waiter.join();

  int plain = 5;
  {
    std::atomic_ref r(plain);
    r += 3;
    r++;
    int e = 9;
    bool swapped = r.compare_exchange_strong(e, 20);
    printf("%d %d\n", swapped, r.load());
    r.fetch_or(1);
  }
  std::atomic<double> d = 1.5;
  d += 2;
  d.fetch_sub(0.5);
  printf("%d %g\n", plain, d.load());
}
