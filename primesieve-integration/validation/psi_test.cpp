#include "PseudosquaresTest.hpp"
#include <iostream>
using primesieve::PseudosquaresTest;
int main() {
  // psi_11 = 3825123056546413051 is a strong pseudoprime to all prime
  // bases <= 31. Smallest prime factor 149491 > s = 10^5: survives the
  // sieve, p = 157 (L_157 > n / s), must be rejected.
  uint64_t n = 3825123056546413051ull;
  PseudosquaresTest t; t.init(n, 100000);
  std::cout << "valid parameters (s = 1e5):  isPrime = " << t.isPrime(n) << " (expected 0)" << std::endl;
  // Deliberately INVALID parameters (precondition violated: n has a
  // prime factor <= s): s = 1e13 gives p = 31 and the test accepts n.
  PseudosquaresTest bad; bad.init(n, 10000000000000ull);
  std::cout << "invalid parameters (s = 1e13, p = 31): isPrime = " << bad.isPrime(n) << " (shows why n / s < L_p and the precondition matter)" << std::endl;
}
