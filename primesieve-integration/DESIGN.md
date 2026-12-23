# Pseudosquares Prime Sieve in primesieve: design analysis

This document analyzes how to add J. P. Sorenson's Pseudosquares Prime Sieve
(PSS) to primesieve for short intervals, cleanly and without overhead when it
is not used. The design was checked with a throwaway prototype (see
[Appendix A](#appendix-a-the-prototype)). All file and line references are to
primesieve commit `7279948` ("Rename checkedAdd/checkedSub to
saturatingAdd/saturatingSub").

## 0. Summary

1. **Dispatch.** Every public path (CLI, `count_*`, `print_*`, `nth_prime`,
   C and C++ iterators, `generate_primes`, `generate_n_primes`, C API) ends
   in one of two classes derived from `Erat`: `CountPrintPrimes` or
   `PrimeGenerator`. Both call `Erat::init(start, stop, ...)`. That function
   sees the final interval of every path, after `ParallelSieve` has split
   it into thread chunks and after the iterator has picked its chunk size.
   So there is exactly **one algorithmic dispatch point: `Erat::init()`**.
   The CLI needs no dispatch of its own.
2. **One policy change outside `Erat`.** `IteratorHelper` (the iterator's
   chunk-size policy) currently never makes chunks shorter than about
   √x. Without a change there, iterators would never sieve short intervals
   and would never use the PSS. Both places must read their thresholds from
   one function.
3. **Class design.** The PSS is modeled as *`Erat` with a lower sieving
   limit `s` plus one more cross-off stage*. That stage removes the
   remaining composites in place, using the pseudosquares prime test. A new
   class `PseudosquaresTest` (pure number theory) is owned by `Erat`, just
   like `EratSmall`, `EratMedium` and `EratBig`. There is no new producer
   class, no virtual call and no template.
4. **Bit array reuse.** The layout is identical by construction: the PSS
   stage clears bits in `Erat::sieve_` after the usual cross-off. All
   consumers need **zero changes**: `popcount`, k-tuplet counting,
   printing, and `PrimeGenerator`'s AVX-512, AVX2, NEON and default
   kernels.
5. **Overhead when the PSS is not used:** one O(1) policy call per
   `Erat::init()`, one predictable branch per segment and 8 bytes per
   `Erat` object. No hot loop changes.
6. **The prototype works.** It changes 7 files (+483/−3) and passes all
   existing tests, randomized differential tests and Debug builds. Measured
   on this 4-core 2.1 GHz cloud VM, with the prototype test code
   unoptimized:

   | Operation                              | SoE (current)      | PSS (prototype) |
   |----------------------------------------|--------------------|-----------------|
   | `iterator(1e18).next_prime()`          | 1.17 s, 229 MB     | 5.7 ms, 4 MB    |
   | `iterator(1e19).next_prime()`          | 3.84 s, 658 MB     | 5.9 ms, 4 MB    |
   | `iterator(1e19).prev_prime()`          | 10.3 s, 1884 MB    | 6.5 ms, 4 MB    |
   | `nth_prime(10, 1e19)`                  | 1.21 s             | 0.63 ms         |
   | `generate_primes(1e19, 1e19+1e5)`      | 0.92 s             | 13 ms           |
   | count primes in `[1e19, 1e19+1e6]`     | 0.89 s             | 0.11 s          |

7. **Threshold.** The measured crossover is about 1 to 3.5 times x^(1/3)
   for x from 1e12 to 1e19, so x^(1/3) is a safe, conservative starting
   point. The data fit the cost model Δ* ∝ √x / π(p) better (§8.2), which
   grows faster than x^(1/3). The final threshold is best a benchmarked
   table indexed by `ilog2(stop)`.
8. **Two misprints in the pseudosquares table.** Table 1 of Sorenson's
   paper (arXiv:1001.3316), and therefore the Pseudosquares-Prime-Sieve
   table, prints L_229 and L_353 = L_359 with one wrong digit each. Both
   printed values are smaller than the corrected values, which is the safe
   direction, so no wrong result is possible. Details and fixes are in
   §6.2.

## 1. How primesieve's call paths converge

| Entry point | Path | Sieve producer |
|---|---|---|
| `primesieve` CLI (count, print) | `main.cpp:106 sieve()` → `ParallelSieve::sieve()` → per thread chunk `PrimeSieve::sieve()` (`PrimeSieveClass.cpp:291`) | `CountPrintPrimes` |
| CLI `--nth-prime` | `main.cpp:168` → `ParallelSieve::nthPrime()` → `nthPrime.cpp`: counting (`ParallelSieve`) or `primesieve::iterator` | both |
| `count_primes()`, `count_twins()`, …, C API | `api.cpp` → `ParallelSieve` | `CountPrintPrimes` |
| `print_primes()`, …, C API | `api.cpp` → `PrimeSieve` | `CountPrintPrimes` |
| `nth_prime()` | `api.cpp:41` → `ParallelSieve::nthPrime()` | both |
| `primesieve::iterator`, `primesieve_iterator` | `iterator.cpp:137/177`, `iterator-c.cpp:132/189` → `IteratorHelper::updateNext/updatePrev` → `newPrimeGenerator(start, stop)` | `PrimeGenerator` |
| `generate_primes()`, `generate_n_primes()` (C++ `StorePrimes.hpp`, C API) | iterator with `stop_hint` | `PrimeGenerator` |
| (internal) sieving primes | `SievingPrimes : Erat`, interval `[165, √stop]` | never the PSS |

All producers derive from `Erat` and call
`Erat::init(start, stop, sieveSize, memoryPool)` (`Erat.cpp:63`). That is
the one place that knows the `[start, stop]` of every interval that is
actually sieved.

## 2. Dispatch points

### 2.1 Algorithmic dispatch: `Erat::init()`

```cpp
void Erat::init(uint64_t start, uint64_t stop,
                uint64_t maxSieveSize, MemoryPool& memoryPool)
{
  ...
  start_ = start;
  stop_ = stop;
  maxSievingPrime_ = isqrt(stop);

  // Short intervals are sieved using the Pseudosquares Prime Sieve:
  // sieve with the primes <= s and remove the remaining composites
  // (whose prime factors are all > s) using the pseudosquares prime
  // test, see crossOff().
  uint64_t s = PseudosquaresTest::getSievingLimit(start, stop);
  if (s)
  {
    maxSievingPrime_ = s;
    pseudosquaresTest_.init(stop, s);
  }
  ...
}
```

Why the dispatch belongs here:

* It sees the final interval of every path, after thread splitting and
  iterator chunking. So the decision always matches the work actually done.
* It runs once per interval, outside all hot loops.
* The assumption "the sieving limit is √stop" is built in at exactly two
  places, both in the `Erat` family, and those are the two lines to change:
  `Erat::initAlgorithms()` (`Erat.cpp:102`, `sqrtStop = isqrt(stop_)`) and
  `SievingPrimes::init()` (`SievingPrimes.cpp:38`,
  `stop = isqrt(erat->getStop())`). Both read `maxSievingPrime_` instead.
* The consumers' per-segment loops already add only the sieving primes
  `<= isqrt(segmentHigh_)` (`CountPrintPrimes.cpp:152`,
  `PrimeGenerator.cpp:272`). Because `SievingPrimes` now stops at `s`, each
  segment is sieved by the primes up to `min(s, √segmentHigh)`. That is
  exactly the corrected bound `min(s, sqrt(r))` from the
  Pseudosquares-Prime-Sieve README, with no extra code.
* `SievingPrimes` can never select the PSS. Its interval starts at 165, so
  the guard `s² < start` (§7.2) always fails. An `ASSERT` documents this.

### 2.2 Policy point: `IteratorHelper`

`getNextDist()` (`IteratorHelper.cpp:27`) uses `minDist = sqrt(start)`.
`getPrevDist()` (`IteratorHelper.cpp:37`) defaults to `2 * sqrt(stop)`,
clamped by `MIN_CACHE_ITERATOR` and `MAX_CACHE_ITERATOR`. For the sieve of
Eratosthenes that is right: a chunk must be at least about √x long to
amortize the O(√x) setup. With that policy, though, every iterator chunk is
at least √x long and is never short enough for the PSS.

The proposed policy is:

1. While `dist <= PseudosquaresTest::maxDistance(n)`, start small (about
   2^10 primes, i.e. 1024·ln n) and multiply by 4 on each refill.
2. Once the next distance would exceed `maxDistance(n)`, fall through to
   today's code unchanged. The next chunk is then at least √x long.

```cpp
/// Distance of the next chunk if it can be sieved using the
/// Pseudosquares Prime Sieve (no O(sqrt(n)) setup), else 0.
uint64_t getPseudosquaresDist(uint64_t n, uint64_t dist)
{
  uint64_t maxDist = PseudosquaresTest::maxDistance(n);
  if (!maxDist)
    return 0;

  double logn = std::log(std::max(10.0, (double) n));
  uint64_t minDist = (uint64_t) (config::PSS_ITERATOR_PRIMES * logn);
  dist = std::max(dist * 4, minDist);
  return (dist <= maxDist) ? dist : 0;
}
// getNextDist(start, dist) and getPrevDist(stop, dist) call this first.
```

The worst case is bounded by the geometric growth. All PSS chunks before
the switch together cover at most 4/3 of one maximal PSS chunk. That costs
about as much as one sieve of Eratosthenes setup at the crossover. So a
long iteration pays at most about one extra SoE initialization, while a
short iteration is 100 to 1000 times faster.

The `stop_hint` path needs no change. `updateNext()` creates
`[start, stopHint + maxPrimeGap]` (`IteratorHelper.cpp:55`), and
`Erat::init()` decides for that interval. `generate_primes()`,
`generate_n_primes()` and `nth_prime()` (small n) take this path.

**Invariant.** `IteratorHelper` and `Erat::init()` must agree. If the
iterator picks `dist <= maxDistance(n)`, `Erat::init()` must select the
PSS. Otherwise every refill would pay the full O(√x) setup on a tiny chunk,
which is catastrophic. This is guaranteed when:

* both use the same function `maxDistance()`;
* `maxDistance()` is non-decreasing in `n`, and the iterator passes
  `n = start` (forward) or `n = stop` (backward), while `Erat` uses `stop`;
* `getSievingLimit()` returns non-zero whenever
  `dist <= maxDistance(stop)`. The only exceptions are its guards
  (`s > 163`, `s² < start`), and the minimum stop rules those out.

Add a unit test for this invariant.

### 2.3 Places that need no change

| Place | Why no change is needed |
|---|---|
| CLI (`src/app`) | It sieves through `ParallelSieve` → `Erat::init()`. Only an optional option to force the algorithm is useful (§7.3). |
| `ParallelSieve::idealNumThreads()` (`ParallelSieve.cpp:90`) | The per-thread minimum is `max(√stop/5, MIN_THREAD_DISTANCE = 1e7)`. As long as `maxDistance` stays below 1e7, PSS intervals always run on one thread, and the chunks of larger intervals (at least 1e7 long) always use the SoE. x^(1/3) is at most 2.6e6 for 64 bits, and the measured crossovers (§8.2) are below 1e7 too. The two policies are consistent. Running PSS intervals on several threads is an optional follow-up (§12). |
| `nthPrime.cpp:75/149` | The count-versus-iterate rule is `dist > isqrt(x)/10`. For small n it iterates with a `stop_hint`, so the PSS is chosen automatically (`nth_prime(10, 1e19)`: 1.21 s → 0.63 ms). |
| `api.cpp`, `iterator.cpp`, `iterator-c.cpp`, `StorePrimes.hpp`, `PrimeSieve`, `CountPrintPrimes`, `PrimeGenerator*` | No change. |

## 3. Class design

### 3.1 Today

`Erat` produces segments. It owns `sieve_`, `segmentLow_` and
`segmentHigh_`, and each segment goes through `preSieve()`,
`mergeOverflow()` and `crossOff()`. `crossOff()` calls `EratSmall`,
`EratMedium` and `EratBig`, each guarded by `hasSievingPrimes()`. The
consumers inherit from `Erat` and read `sieve_` directly.

### 3.2 Proposed: PSS = `Erat` with limit s + test stage

```
Erat::sieveSegment()
  preSieve()          multiples of primes <= 163           (unchanged)
  mergeOverflow()                                          (unchanged)
  crossOff()
    EratSmall / EratMedium / EratBig
                      sieving primes <= maxSievingPrime_   (isqrt(stop) or s)
    testSurvivors()   NEW, PSS only: unset the bits of the composites
                      whose prime factors are all > s
```

Changes in `Erat`:

```cpp
// Erat.hpp
class Erat
{
public:
  uint64_t getMaxSievingPrime() const { return maxSievingPrime_; } // for SievingPrimes
  ...
private:
  /// isqrt(stop_) for the sieve of Eratosthenes,
  /// s < isqrt(stop_) for the Pseudosquares Prime Sieve
  uint64_t maxSievingPrime_ = 0;
  ...
  PseudosquaresTest pseudosquaresTest_;
  NOINLINE void testSurvivors();
};

// Erat.cpp
void Erat::crossOff()
{
  if (eratSmall_.hasSievingPrimes())
    eratSmall_.crossOff(sieve_);
  if (eratMedium_.hasSievingPrimes())
    eratMedium_.crossOff(sieve_);
  if (eratBig_.hasSievingPrimes())
    eratBig_.crossOff(sieve_);
  if (pseudosquaresTest_.isEnabled())
    testSurvivors();
}

/// Pseudosquares Prime Sieve: the remaining 1 bits are primes and
/// composites whose prime factors are all > s. Unset the latter.
void Erat::testSurvivors()
{
  uint64_t* sieve = sieve_.data();
  uint64_t low = segmentLow_;

  for (std::size_t i = 0; i < sieve_.size(); i++, low += 240)
  {
    uint64_t bits = to_littleendian(sieve[i]);
    uint64_t composites = 0;

    for (uint64_t b = bits; b != 0; b &= b - 1)
      if (!pseudosquaresTest_.isPrime(nextPrime(b, low)))
        composites |= b & (0 - b);

    if (composites)
      sieve[i] = to_littleendian(bits & ~composites);
  }
}
```

`Erat::sieveLastSegment()` (`Erat.cpp:277`) must call `crossOff()` *after*
unsetting the bits > stop and zeroing the padding bytes. The test must only
see numbers <= stop; in the last segment, numbers > stop can even be
>= 2^64. For the sieve of Eratosthenes the move changes nothing:
`EratSmall`, `EratMedium` and `EratBig` only ever clear bits, and AND masks
commute. The prototype was validated with exactly this order. A separate
call after the masks would also work, but then `crossOff()` would no longer
mean "remove all composites of this segment".

Use the existing `Erat::nextPrime()` (`Erat.hpp:84`), not `ctz64()`.
`nextPrime()` is primesieve's portable "lowest set bit → number" primitive,
with `ctz64` and De Bruijn fallbacks. The prototype calls `ctz64()`
directly, which `ctz.hpp` does not provide on every target. For example,
32-bit MSVC builds (x86, ARM32) without C++20 `<bit>` have no `ctz64()`, so
the prototype would not compile there. Where `ctz64()` exists without
`CTZ64_SUPPORTS_ZERO`, it is also undefined for 0.

The new class `PseudosquaresTest` holds the number theory and the policy:

```cpp
class PseudosquaresTest
{
public:
  /// Policy (single source of truth, used by Erat::init() and
  /// IteratorHelper). Largest stop - start for which the
  /// Pseudosquares Prime Sieve is used, 0 if never.
  static uint64_t maxDistance(uint64_t stop);
  /// Sieving limit s if [start, stop] shall be sieved using the
  /// Pseudosquares Prime Sieve, else 0 (sieve of Eratosthenes).
  static uint64_t getSievingLimit(uint64_t start, uint64_t stop);

  /// Selects the largest base p: smallest prime with L_p > stop / s
  void init(uint64_t stop, uint64_t sievingLimit);
  bool isEnabled() const { return maxBaseIdx_ != 0; }
  /// @pre n <= stop, n odd, n has no prime factor <= sievingLimit
  bool isPrime(uint64_t n) const;

private:
  std::size_t maxBaseIdx_ = 0;
};
```

Why split the code this way:

* `Erat` keeps all knowledge of the bit layout (`bitValues`, `nextPrime()`,
  the 240-numbers-per-word stride) in one place.
* `PseudosquaresTest` can be unit-tested on plain integers, without a sieve.
* It follows existing patterns. `Erat` already owns its cross-off
  algorithms as members, chosen by `hasSievingPrimes()`, and they are
  `NOINLINE crossOff(Vector<uint64_t>&)` functions. `IteratorHelper` already
  queries a static policy of a sieve class (`PrimeGenerator::maxCachedPrime()`).

### 3.3 Alternatives considered and rejected

| Alternative | Why rejected |
|---|---|
| A separate PSS producer class, with consumers templated or virtual over two producers | It duplicates segmentation, pre-sieving, start and stop masking and the small-prime sieve, which the PSS needs too. The consumers inherit from `Erat`, so they would need templates (doubling the SIMD kernels' code size) or virtual calls in hot paths. |
| Dispatch in each API function | About 20 entry points, including the C API and two iterator implementations. It is still wrong after `ParallelSieve` splits intervals. |
| PSS only for count and print (in `PrimeSieve`) | It misses the iterators, which gain the most (§0). |
| The odd-only bitmap of Pseudosquares-Prime-Sieve | It would need separate consumers. Mod 30 has 8 candidates per 30 numbers instead of 15, so fewer bits to test, and pre-sieving the primes <= 163 is free. |

**No major restructuring is needed.** The existing producer/consumer split
already has the right seam. A larger refactor, such as a strategy object for
"the sieve algorithm", would add indirection without removing any of the
changes above.

## 4. Reusing the sieve array

* **Layout** (unchanged): bit k of byte i is
  `segmentLow_ + 30*i + {7,11,13,17,19,23,29,31}[k]`. One 64-bit word holds
  240 numbers and is converted with `to_littleendian`.
* After `testSurvivors()`, the invariant "bit set ⇔ prime" holds exactly as
  after a full sieve of Eratosthenes. So all consumers work unmodified:
  * `CountPrintPrimes`: `popcount`, `countRuns<k>` (k-tuplets),
    `printPrimes`, `printkTuplets` and status output;
  * `PrimeGenerator`: `fillNextPrimes()` and `fillPrevPrimes()` in
    `PrimeGenerator_x86_avx512.hpp`, `_x86_avx2.hpp`, `_arm_neon.hpp` and
    `_default.hpp`.
* **Extracting candidates for the test.** A scalar `nextPrime()` loop is
  enough. The test costs about 10^4 cycles per prime (about 32 modular
  exponentiations of about 350 cycles each), while extracting one bit costs
  about 2 cycles, so extraction is under 0.1% of the PSS time. Reusing the
  SIMD kernels for candidates would add coupling for no measurable gain. If
  batching several candidates is added later, `Erat` can fill a small buffer
  with `nextPrime()` and pass the batch to the test.
* **Order of operations.** The stage runs after every AND mask: the start
  mask in `preSieve()`, and the stop mask and padding in
  `sieveLastSegment()`. So only numbers in `[start, stop]` are tested.

## 5. Overhead when the PSS is not used

| Where | Cost |
|---|---|
| `Erat::init()` | One `getSievingLimit()` call. Below the minimum stop it is 1 or 2 compares; above it, one table lookup (or `cbrt`) and compares. `Erat::init()` itself costs at least tens of µs (allocation, `EratBig` init). |
| Each segment | `if (pseudosquaresTest_.isEnabled())`: one load and one predictable branch per segment. A segment typically covers 32 KiB to 8 MiB of sieve, about 1e6 to 2.5e8 numbers. |
| Each iterator refill | One `maxDistance()` call. Refills grow geometrically. |
| Memory | 8 bytes per `Erat` object. |
| Hot loops | Unchanged: pre-sieve, `EratSmall`, `EratMedium`, `EratBig`, `popcount`, k-tuplets, print, `PrimeGenerator` kernels. The stage is `NOINLINE`, so `Erat::crossOff()` only gains a call. |

Measured with the AGENTS.md benchmarks, minimum of 3 alternating runs on
this shared VM:

| Benchmark | Baseline | Prototype |
|---|---|---|
| `./primesieve 1e11 -t1 -q --time` | 13.97 s | 14.33 s |
| `examples/cpp/primesieve_iterator` | 1.18 s | 1.09 s |
| `examples/cpp/prev_prime` | 1.70 s | 1.49 s |

The differences go in both directions (−12% to +3%), even though both builds
run the same code paths here (all x < 1e10). This is VM noise. Please rerun
the benchmarks on a quiet machine as AGENTS.md describes.

## 6. The PSS module

### 6.1 Parameters

* **s** (sieving limit): `s = c·Δ` with Δ = stop − start (`c = 4` in the
  prototype). Clamp to `[1000, isqrt(stop)/4]`, and require `s > 163` and
  `s² < start`; otherwise use the SoE. A larger `s` means fewer composite
  survivors and a smaller `n/s`, hence fewer bases. Each doubling of `s`
  saves about one base out of about 30, so the effect is small. Tune `c` by
  benchmark; values from 1 to 8 are probably all fine.
* **p** (largest base): the smallest prime with `L_p > stop / s`, computed
  once per interval with `stop`, the largest n. Integer division is fine:
  `L_p > floor(stop/s)` implies `L_p > stop/s`. With s = 4·x^(1/3), the
  number of bases π(p) is 17 at 1e12, 23 at 1e15 and 32 at 1e18 to 2^64.
* **Precondition of the test:** n has no prime factor <= s, which the sieve
  guarantees. It matters: ψ₁₁ = 3825123056546413051 = 149491·747451·34233211
  is a strong pseudoprime to all prime bases <= 31. With s = 1e5 (so p = 157)
  the test rejects it. With deliberately invalid parameters (s = 1e13, so
  p = 31, although n has a prime factor < s) the test accepts it.

### 6.2 The pseudosquares table, and two misprints in the source

For 64 bits, the table needs L_3 … L_271 and L_277 > 2^64, saturated to
2^64 − 1 as a sentinel (58 + 1 entries).

The table in Pseudosquares-Prime-Sieve matches Table 1 of Sorenson,
*Sieving for pseudosquares and pseudocubes in parallel…* (arXiv:1001.3316).
I checked every entry against the definition: L ≡ 1 (mod 8), L is not a
square, (L/q) = 1 for all odd primes q <= p, L fails at the next prime when
the next entry differs, and the table is non-decreasing. Two entries fail:

| p | Printed in Table 1 (and in the repo) | Problem | Only valid one-digit correction |
|---|---|---|---|
| 229 | 196640**1**48121928601 | divisible by 3 (digit sum 69) | 196640**2**48121928601 |
| 353, 359 | 295363**1**87400900310880401 | not a residue mod 7 | 295363**4**87400900310880401 |

For each misprint I tested all single-digit substitutions, insertions,
deletions and digit swaps. Exactly one variant satisfies the definition in
the right range (L_227 < L_229 <= L_233 and L_349 < L_353 <= L_367). For a
random candidate the chance of passing is about 2^-49 (p = 229) and 2^-70
(p = 353), so the corrections are essentially certain. Each corrected value
is also a residue up to exactly p and fails at the next prime, consistent
with the neighboring entries. The values for p = 3 to 97 were also confirmed
minimal by brute force. I could not reach OEIS A002189 or Bernstein's
pseudosquare table from this sandbox to cross-check.

**Impact: none on correctness, in either codebase.** Both printed values are
*smaller* than the corrected ones, and a table value at or below the true
L_p is always safe:

* Choosing p needs the true `L_p > stop/s`. A smaller table value only makes
  the choice more conservative (more bases).
* The fallback's early exit "+1 for every base up to q and L_q > n ⇒
  composite" stays valid. A smaller table value only delays the exit.

For 64-bit primesieve the L_229 entry is reached only in the fallback, since
`s >= 1000` gives `stop/s <= 1.8e16 < L_227`. The L_353 entry is above 2^64
and matters only to the 128-bit Pseudosquares-Prime-Sieve.

**Recommendation:** use the corrected values, and add a unit test that checks
the defining properties of every entry. It is cheap and would have caught
both misprints.

### 6.3 The test (same as Pseudosquares-Prime-Sieve)

n is prime if and only if all of these hold:

* q^((n−1)/2) ≡ ±1 (mod n) for every prime q <= p;
* 2^((n−1)/2) ≡ −1 if n ≡ 5 (mod 8);
* if n ≡ 1 (mod 8), some q^((n−1)/2) ≡ −1.

When n ≡ 1 (mod 8) and every base gave +1, use your fallback: test q > p
until a −1 is found (prime), a value other than ±1 is found (composite), or
L_q > n (composite). The prime power caveat (n > 6.4·10^37) is irrelevant
for 64 bits. Test base 2 first: about 35% of survivors are composites
(s ≈ 4e6 at 1e18: survivor density e^-γ/ln s ≈ 0.037, against prime density
1/ln x ≈ 0.024), and nearly all of them fail at base 2. They cost about 1.7%
of the total test time.

### 6.4 64-bit Montgomery arithmetic (no external library)

About 120 lines are enough:

* `nInv = n^-1 mod 2^64` by Newton: start from `(3n) XOR 2` (5 bits), then
  4 steps `inv *= 2 − n·inv`.
* `one = 2^64 mod n = (0 − n) % n` (one 64-bit division per candidate), and
  `minusOne = n − one`.
* REDC for all odd n < 2^64, with inputs below n:
  `m = lo·nInv; r = hi − mulhi(m, n); if (hi < mulhi(m, n)) r += n;`. The
  low halves cancel exactly and the result is in (−n, n), so no overflow is
  possible.
* Modular add without overflow: `t = n − b; a >= t ? a − t : a + b`.
* Base 2: square and double with modular adds, with no conversion.
* Other bases: convert to Montgomery form with double-and-add on `one`
  (q <= 277, so at most about 18 modular adds), or compute R² mod n lazily,
  only after base 2 has passed. The prototype computes R² eagerly with a
  128-bit `%`; avoid that.
* Interleave 4 independent exponentiations for instruction-level
  parallelism.

### 6.5 Portability of the 64×64 → 128-bit multiply

| Target | Implementation |
|---|---|
| GCC, Clang on 64-bit targets (`__SIZEOF_INT128__`) | `__uint128_t`. Spell it this way: `unsigned __int128` fails `-pedantic -Werror` with GCC 13; `__uint128_t` passes with GCC and Clang. |
| MSVC x64, ARM64 | `__umulh(a, b)` for the high half, `a * b` for the low half |
| Everything else (x86-32, ARM32, wasm32, …) | Portable 32×32 → 64 decomposition: `mid = (p0>>32) + (uint32)p1 + (uint32)p2; hi = p3 + (p1>>32) + (p2>>32) + (mid>>32)` |

Put this in one small helper (`mulHigh()`) next to the Montgomery code.
primesieve's CI covers these targets, so all three branches must compile.

### 6.6 Cost and future optimizations

The prototype needs about 5 µs per prime at 1e18 to 1e19 (32 bases). That is
about 330 to 350 cycles per 64-bit modular exponentiation, i.e. about 93 REDC
multiplications of 3 hardware multiplies each. This is roughly 80% of the
multiplier's throughput, so further gains must come from **fewer
multiplications**, not lower latency:

* sliding-window exponentiation: about 20% fewer multiplications;
* fewer bases, through a larger `s`: small gains;
* lazy R² and conversions by modular add (see above): helps composites.

One side note. Because the stage sits behind `isPrime()`, swapping in a
cheaper deterministic 64-bit test (BPSW, verified for all n < 2^64, or
Miller–Rabin with Sinclair's 7 bases) would be a local change. It needs about
3 to 7 modular exponentiations per prime instead of 17 to 32, which would
move the crossover up by a similar factor. The design does not depend on
this choice.

## 7. Policy and configuration

### 7.1 `maxDistance(stop)`

* It returns 0 below `PSS_MIN_STOP`. At 1e10 the SoE was never slower, and
  both took about a millisecond or less. At 1e12 the crossover is about
  1e4 = x^(1/3). So `PSS_MIN_STOP` should be about 1e11 to 1e12, to be
  confirmed by benchmark.
* Above it, start with `FACTOR_PSS · x^(1/3)` (factor 1.0). Then replace it
  with a `constexpr` table of distances indexed by `ilog2(stop)` (64
  entries), filled from benchmarks. A table uses no floating point, is
  monotonic by construction (a unit test checks this), and fits the true
  crossover, which grows faster than x^(1/3) (§8.2).

### 7.2 `getSievingLimit(start, stop)`

It returns 0 if `stop − start > maxDistance(stop)`. Otherwise it computes
`s` as in §6.1, with the guards `s > 163` and `s² < start`.

### 7.3 Forcing mode (needed for tests and for your threshold benchmarks)

Tests and benchmarks need a way to force the PSS or the SoE for any interval.
I recommend a process-wide internal setting, like `sieve_size` and
`num_threads` in `api.cpp`, with the values AUTO (default), NEVER and ALWAYS,
read by `maxDistance()`. It cannot be a per-`PrimeSieve` flag, because the
iterators have no `PrimeSieve` object. The CLI already includes internal
headers, so it can set the value through an option such as
`--algorithm=auto|eratosthenes|pseudosquares` (or a hidden option). The tests
in `test/` can set it too. The prototype uses environment variables
(`PSS_MODE=off|force`, `PSS_FACTOR`, `PSS_SFACTOR`, `PSS_MINSTOP`); that is
only acceptable for a prototype.

Note: never run `./primesieve --test` in ALWAYS mode. It sieves k-tuplets
in intervals 10^10 wide, which would take hours.

### 7.4 Iterator start size

`PSS_ITERATOR_PRIMES = 2^10` gives a first `next_prime()` latency of about
5.5 ms at 1e18 (1000 primes at about 5 µs each). With 2^6 it would be about
0.35 ms, and long iterations would cost only a few extra refills. This is a
latency-versus-throughput choice for you.

## 8. Measurements

All single-threaded, prototype as in Appendix A, on this 4-core 2.1 GHz
cloud VM.

### 8.1 Seconds to count the primes in [x, x + Δ]

| x | Δ = 1e3 SoE / PSS | 1e4 | 1e5 | 1e6 | 1e7 |
|---|---|---|---|---|---|
| 1e10 | 0.000 / 0.000 | 0.000 / 0.001 | 0.000 / 0.005 | 0.001 / 0.065 | 0.002 / 0.586 |
| 1e12 | 0.001 / 0.000 | 0.001 / 0.001 | 0.001 / 0.007 | 0.002 / 0.067 | 0.005 / 0.713 |
| 1e14 | 0.004 / 0.000 | 0.005 / 0.001 | 0.005 / 0.009 | 0.009 / 0.064 | 0.020 / 0.573 |
| 1e16 | 0.035 / 0.000 | 0.035 / 0.001 | 0.039 / 0.012 | 0.042 / 0.122 | 0.085 / 1.004 |
| 1e18 | 0.292 / 0.000 | 0.313 / 0.001 | 0.286 / 0.015 | 0.336 / 0.130 | 0.428 / 1.270 |
| 1e19 | 1.108 / 0.000 | 1.041 / 0.002 | 0.903 / 0.013 | 0.887 / 0.112 | 0.963 / 1.287 |

### 8.2 Crossover and cost model

The crossover Δ* below is interpolated: PSS time is proportional to Δ, and
SoE time is nearly flat.

| x | Δ* (approx.) | x^(1/3) | Δ*/x^(1/3) | π(p) at s = 4Δ* | k = Δ*·π(p)/√x |
|---|---|---|---|---|---|
| 1e12 | 1e4 | 1e4 | 1.0 | 17 | 0.17 |
| 1e14 | 5.5e4 | 4.6e4 | 1.2 | 22 | 0.12 |
| 1e16 | 3.3e5 | 2.2e5 | 1.5 | 26 | 0.09 |
| 1e18 | 2.5e6 | 1e6 | 2.5 | 30 | 0.08 |
| 1e19 | 7.5e6 | 2.2e6 | 3.5 | 32 | 0.08 |

Cost model:

* SoE on a short interval: setup ∝ π(√x) ≈ 2√x/ln x.
* PSS: ∝ Δ·π(p)/ln x (primes times bases).
* Hence Δ* ∝ √x/π(p); the ln x cancels.

From 1e14 to 1e19, k stays between 0.08 and 0.12, while Δ*/x^(1/3) grows
from 1.2 to 3.5. So x^(1/3) is conservative at large x. At Δ ≈ 5e6 near 1e19 it
picks the SoE (0.93 s), although the PSS would take about 0.6 s. Hence the
recommendation of a benchmarked table (§7.1). Optimizing the test (§6.6)
moves Δ* up proportionally.

### 8.3 Iterator and API calls

| Call | x | SoE time / max RSS | PSS time / max RSS |
|---|---|---|---|
| `next_prime()` (first) | 1e18 | 1.17 s / 229 MB | 5.7 ms / 4 MB |
| `next_prime()` (first) | 1e19 | 3.84 s / 658 MB | 5.9 ms / 4 MB |
| `prev_prime()` (first) | 1e18 | 2.83 s / 681 MB | 6.6 ms / 4 MB |
| `prev_prime()` (first) | 1e19 | 10.3 s / 1884 MB | 6.5 ms / 4 MB |
| `nth_prime(10, x)` | 1e18 | 0.33 s | 0.39 ms |
| `nth_prime(10, x)` | 1e19 | 1.21 s | 0.63 ms |
| `nth_prime(−10, x)` | 1e18 | 0.38 s | ≈ 0.6 ms |
| `nth_prime(−10, x)` | 1e19 | 1.04 s | ≈ 0.6 ms |
| `generate_primes(x, x+1e5)` | 1e18 | 0.36 s | 15 ms |
| `generate_primes(x, x+1e5)` | 1e19 | 0.92 s | 13 ms |

The memory drop (up to 1.9 GB → 4 MB) is a robustness gain of its own on
small machines.

## 9. Validation done on the prototype

All of these passed:

* **Release build** with `-Wall -Wextra -pedantic -Werror`: no warnings.
  `./primesieve --test` passed, `1e10` gives 455052511, and `1e9 --nth-prime`
  gives 22801763489.
* **Debug build** (`-O1`, `ENABLE_ASSERT`, `BUILD_TESTS`): 34/34 ctest,
  `--test`, and the checks above.
* **Sorenson's interval counts** π[10^n, 10^n + 10^6] for n = 10 … 19 (43427,
  39434, 36249, 33456, 30892, 28845, 27168, 25463, 24280, 23069): identical
  with forced PSS, auto and forced SoE.
* **Randomized differential tests** (`validation/difftest.py`): forced PSS
  against forced SoE. Counts of primes and all 6 k-tuplet types, `--print`
  and `--print=k`, over 380 random intervals (15% ending near 2^64), plus 60
  more in the Debug build: 0 mismatches.
* **Iterator differential tests** (`validation/itertest.cpp`): next and prev,
  with and without `stop_hint`, direction switches, `jump_to`,
  `generate_primes`, `generate_n_primes`, `nth_prime(±n)`, over 60 random
  starts. Forced PSS, auto, and a tiny threshold (frequent PSS ↔ SoE
  switching) all match forced SoE (3.0 s against 4 min 53 s). Also passed in
  the Debug build.
* **Unit tests of rare paths** (`validation/fallback_test.cpp`,
  `validation/psi_test.cpp`):
  * 10001584849 (n ≡ 1 mod 8, all bases <= 43 give +1; s = 1e4, p = 37,
    so it needs the fallback) → prime;
  * the Chernick Carmichael numbers 10478971179371449, 10555906290714721,
    10699783088092489 and 10723623830510329 (≡ 1 mod 8, all factors > 1e5,
    s = 1e5) → composite;
  * ψ₁₁ = 3825123056546413051 → composite;
  * 18446744073709551557 (the largest 64-bit prime) → prime.
* **Pseudosquare table:** property check of all entries, and brute-force
  minimality for p = 3 … 97 (`validation/pss_brute.c`, §6.2).

## 10. Pitfalls checklist

* Test only after the stop mask, so no number > stop (possibly >= 2^64)
  reaches the test.
* Guards `s > 163` and `s² < start`. Choose p with `stop`, the maximum n.
* Keep the n ≡ 1 (mod 8) fallback, with the table up to L_271 plus the
  L_277 sentinel.
* Table values must never exceed the true L_p; see the property test (§6.2).
* REDC must be valid for the full range (n up to 2^64 − 59). Use the
  overflow-free modular add.
* Use `to_littleendian()` for sieve words (big-endian targets).
* Use `Erat::nextPrime()` instead of `ctz64()` (portability).
* `IteratorHelper` and `Erat::init()` must use the same policy function
  (§2.2 invariant).
* `SievingPrimes` must never use the PSS (guaranteed by `s² < start`; add an
  `ASSERT`).
* Thread safety: the tables are `const` and each `Erat` has its own test
  object. The forcing mode is set once before sieving, like `sieve_size`.

## 11. Implementation plan (suggested commits)

1. **Refactor, no behavior change:** add `Erat::maxSievingPrime_` and use it
   in `initAlgorithms()` and `SievingPrimes::init()`. Benchmark.
2. Add `PseudosquaresTest` (math only), the `mulHigh()` helper, the table
   (corrected) and unit tests (`test/pseudosquares_test.cpp`: table
   properties, the values from §9, random survivors against a reference
   test).
3. Wire it into `Erat`: policy call, `testSurvivors()`, the
   `sieveLastSegment()` order, and the forcing setting. Add sieve-level
   tests: forced PSS against forced SoE on random intervals, Sorenson's
   counts.
4. Change the `IteratorHelper` policy. Add iterator tests (forced modes,
   direction switches, a tiny threshold).
5. Benchmark and tune: threshold table, `PSS_MIN_STOP`, the s factor and the
   iterator start size. Decide on multi-threading. Rerun the AGENTS.md
   overhead benchmarks.
6. Update the docs and the ChangeLog:
   * `doc/ALGORITHMS.md`, `src/README.md`, `README.md`;
   * the O(√start) and O(√stop) overhead notes in `include/primesieve.hpp`
     (lines 79, 97), `include/primesieve.h` (105, 124),
     `include/primesieve/iterator.hpp` (109–114) and
     `include/primesieve/iterator.h` (140–145);
   * the performance sections of `doc/CPP_API.md` and `doc/C_API.md`;
   * `config.hpp` (new constants), and `help.cpp` and `doc/primesieve.txt`
     if you add a CLI option.

## 12. Open decisions for you

1. Threshold: the form (x^(1/3) start, then a table by `ilog2`?) and
   `PSS_MIN_STOP` (1e11 or 1e12?).
2. The sieving-limit factor `c` in `s = c·Δ`.
3. The forcing mechanism: internal setting only, or also a public API? CLI
   option name, documented or hidden?
4. Iterator start size (2^10 or 2^6 primes).
5. Whether to run PSS intervals on several threads in `ParallelSieve`.
   Chunks re-dispatch consistently, and the PSS has no per-thread √x setup.
   For count and print at Δ near the threshold (0.1 to 0.3 s single-threaded
   at 1e19), this would be a further win.
6. Naming: `PseudosquaresTest`, `testSurvivors()`, the config constants.
7. Optional: benchmark a BPSW or 7-base Miller–Rabin test in the same slot
   (§6.6).

---

## Appendix A: the prototype

`prototype.patch` applies to primesieve `7279948` (`git apply --check`
passes). It is a **throwaway** used to validate the design, not a proposed
implementation. It differs from §3 in these ways:

* its knobs are environment variables (`PSS_MODE=auto|off|force`,
  `PSS_FACTOR`, `PSS_SFACTOR`, `PSS_MINSTOP`);
* it uses `__uint128_t` only, so GCC and Clang on 64-bit targets only;
* it calls `ctz64()` instead of `Erat::nextPrime()`, and its
  `PseudosquaresTest::crossOff()` iterates the bits itself instead of
  `Erat::testSurvivors()`;
* it computes R² with a 128-bit division.

It does use the corrected L_229.

Files changed: `CMakeLists.txt`, `src/Erat.hpp`, `src/Erat.cpp`,
`src/SievingPrimes.cpp`, `src/IteratorHelper.cpp`, and the new
`src/PseudosquaresTest.hpp` and `src/PseudosquaresTest.cpp`.

## Appendix B: validation scripts (`validation/`)

| File | Purpose |
|---|---|
| `difftest.py <primesieve binary> [seed] [count]` | Random intervals; compares `PSS_MODE=force` with `off` for counts (`-c123456`), `--print` and `--print=k`. |
| `itertest.cpp` | Iterator and API checksum. Run with `PSS_MODE=force` and `off` and compare the output. |
| `iter_bench.cpp` | Time and max RSS of single iterator and API calls. |
| `fallback_test.cpp`, `psi_test.cpp` | Direct `isPrime()` tests of the fallback, Carmichael numbers and ψ₁₁. Link with the prototype's `libprimesieve.a` and `-Isrc`. |
| `find_chernick.py` | Generates the Chernick Carmichael test values. |
| `pss_brute.c` | Brute-force computation of L_p, to check the table's minimality for small p. |
| `check_table.py` | Checks the defining properties of every entry in Pseudosquares-Prime-Sieve's table and searches one-edit corrections. |
