#include <primesieve.hpp>
#include <chrono>
#include <iostream>
#include <cstdlib>
#include <string>
#include <sys/resource.h>
#include <vector>

static double now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

int main(int argc, char** argv) {
  std::string mode = argv[1];
  uint64_t x = std::strtoull(argv[2], nullptr, 10);
  double t1 = now();
  uint64_t r = 0;
  if (mode == "next") { primesieve::iterator it(x); r = it.next_prime(); }
  else if (mode == "next1000") { primesieve::iterator it(x); for (int i = 0; i < 1000; i++) r = it.next_prime(); }
  else if (mode == "prev") { primesieve::iterator it(x); r = it.prev_prime(); }
  else if (mode == "nth10") { primesieve::set_num_threads(1); r = primesieve::nth_prime(10, x); }
  else if (mode == "nthm10") { primesieve::set_num_threads(1); r = primesieve::nth_prime(-10, x); }
  else if (mode == "gen") { std::vector<uint64_t> v; primesieve::generate_primes(x, x + 100000, &v); r = v.size(); }
  double t2 = now();
  struct rusage ru; getrusage(RUSAGE_SELF, &ru);
  std::cout << mode << " x=" << x << " result=" << r << " seconds=" << (t2 - t1) << " maxRSS_MB=" << ru.ru_maxrss / 1024 << std::endl;
}
