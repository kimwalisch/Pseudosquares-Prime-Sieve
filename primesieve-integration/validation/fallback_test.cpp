#include "PseudosquaresTest.hpp"
#include <iostream>
#include <stdint.h>

using primesieve::PseudosquaresTest;

// Direct unit tests of PseudosquaresTest::isPrime() for the rare
// fallback paths (n = 1 mod 8 and all bases <= p give +1).
int main()
{
  int fails = 0;
  auto check = [&](uint64_t n, uint64_t stop, uint64_t s, bool expected) {
    PseudosquaresTest t;
    t.init(stop, s);
    bool r = t.isPrime(n);
    std::cout << n << " (stop=" << stop << ", s=" << s << "): isPrime = " << r
              << (r == expected ? "   OK" : "   ERROR") << std::endl;
    fails += (r != expected);
  };
  // Prime n = 1 (mod 8), all bases <= 43 give +1 (from the
  // Pseudosquares-Prime-Sieve README). With s = 10^4 we get
  // stop / s = 10^6 < L_37, i.e. p = 37: needs the fallback.
  check(10001584849ull, 10001584849ull, 10000, true);
  // Chernick Carmichael numbers, all prime factors > 10^5
  check(10478971179371449ull, 10478971179371449ull, 100000, false);
  check(10555906290714721ull, 10555906290714721ull, 100000, false);
  check(10699783088092489ull, 10699783088092489ull, 100000, false);
  check(10723623830510329ull, 10723623830510329ull, 100000, false);
  // Largest 64-bit prime
  check(18446744073709551557ull, 18446744073709551615ull, 1000000, true);
  return fails != 0;
}
