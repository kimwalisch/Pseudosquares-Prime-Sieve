// Independent brute-force check of the pseudosquares L_p <= LIMIT
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
static const int P[] = {3,5,7,11,13,17,19,23,29,31,37,41,43,47,53,59,61,67,71,73,79,83,89,97,101,103,107,109,113};
#define NP (sizeof(P)/sizeof(P[0]))
int main(int argc, char** argv) {
  uint64_t limit = strtoull(argv[1], 0, 10);
  static unsigned char qr[NP][128];
  for (int k = 0; k < (int)NP; k++) { for (int r = 0; r < P[k]; r++) qr[k][r] = 0; for (int r = 1; r < P[k]; r++) qr[k][(r*r) % P[k]] = 1; }
  int best = -1; // largest k such that L_{P[k]} already found
  for (uint64_t n = 9; n <= limit; n += 8) {
    int k = 0;
    while (k < (int)NP && qr[k][n % P[k]]) k++;
    if (k - 1 > best) {
      uint64_t s = (uint64_t) sqrtl((long double) n);
      while (s * s > n) s--; while ((s+1)*(s+1) <= n) s++;
      if (s * s == n) continue; // squares are excluded
      for (int j = best + 1; j <= k - 1; j++) printf("L_%d = %llu\n", P[j], (unsigned long long) n);
      best = k - 1;
    }
  }
  return 0;
}
