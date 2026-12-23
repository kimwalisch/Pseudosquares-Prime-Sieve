#include <primesieve.hpp>
#include <iostream>
#include <random>
#include <vector>
#include <cstdlib>

// Prints a checksum of many iterator/API results; run with
// PSS_MODE=force and PSS_MODE=off and compare the output.
int main(int argc, char** argv)
{
  int seed = std::atoi(argv[1]);
  int iters = std::atoi(argv[2]);
  std::mt19937_64 rng(seed);
  const uint64_t MAX = ~0ull;
  primesieve::set_num_threads(1);

  for (int t = 0; t < iters; t++)
  {
    int e = 10 + rng() % 10;
    uint64_t x = 1;
    for (int i = 0; i < e; i++) x *= 10;
    x += rng() % x;
    if (rng() % 6 == 0) x = MAX - rng() % 2000000;
    uint64_t sum = 0, cnt = 0;

    // next_prime: with and without stop_hint
    {
      uint64_t hint = (rng() % 2) ? MAX : x + rng() % 100000;
      primesieve::iterator it(x, hint);
      int n = rng() % 3000;
      for (int i = 0; i < n; i++) {
        uint64_t p = it.next_prime();
        if (p == 18446744073709551557ull) break;
        sum += p; cnt++;
      }
      // switch direction
      for (int i = 0; i < 50; i++) { uint64_t p = it.prev_prime(); sum += p * 3; cnt++; }
    }
    // prev_prime: with and without stop_hint
    {
      uint64_t hint = (rng() % 2) ? MAX : x - rng() % 100000;
      primesieve::iterator it(x, hint);
      int n = rng() % 3000;
      for (int i = 0; i < n; i++) { uint64_t p = it.prev_prime(); sum += p * 7; cnt++; }
      for (int i = 0; i < 50; i++) {
        uint64_t p = it.next_prime();
        sum += p * 5; cnt++;
        if (p == 18446744073709551557ull) break;
      }
      it.jump_to(x - 12345);
      for (int i = 0; i < 100; i++) { uint64_t p = it.next_prime(); sum += p * 11; cnt++; if (p == 18446744073709551557ull) break; }
    }
    // generate_primes / generate_n_primes / nth_prime
    {
      std::vector<uint64_t> v;
      uint64_t d = rng() % 200000;
      uint64_t stop = (x > MAX - d) ? MAX : x + d;
      primesieve::generate_primes(x, stop, &v);
      for (auto p : v) sum += p * 13;
      cnt += v.size();
      std::vector<uint64_t> w;
      if (x < MAX - 10000000) {
        primesieve::generate_n_primes(rng() % 2000, x, &w);
        for (auto p : w) sum += p * 17;
        cnt += w.size();
        sum += primesieve::nth_prime((int64_t) (rng() % 500), x) * 19;
      }
      sum += primesieve::nth_prime(-(int64_t) (rng() % 500) - 1, x) * 23;
    }
    std::cout << x << " " << cnt << " " << sum << "\n";
  }
}
