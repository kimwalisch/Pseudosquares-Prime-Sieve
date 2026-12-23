#!/usr/bin/env python3
# Checks the defining properties of every pseudosquare L_p in a C++
# table of the form { p, to_uint128("L_p") } (as in
# src/pseudosquares_prime_sieve.cpp of Pseudosquares-Prime-Sieve):
#   1. L_p = 1 (mod 8)
#   2. (L_p / q) = 1 for every odd prime q <= p
#   3. L_p is not a perfect square
#   4. L_p is not a quadratic residue of the next prime if the next
#      table entry differs, and the table is non-decreasing.
# For each violating entry, prints the one-edit variants of the
# printed digits (substitution, insertion, deletion, swap) that
# satisfy the definition between the neighboring entries.
#
# Usage: python3 check_table.py path/to/pseudosquares_prime_sieve.cpp

import itertools, math, re, sys

def primes_upto(n):
    s = [True] * (n + 1); s[0] = s[1] = False
    for i in range(2, math.isqrt(n) + 1):
        if s[i]:
            for j in range(i * i, n + 1, i): s[j] = False
    return [i for i in range(n + 1) if s[i]]

ODD = [q for q in primes_upto(1000) if q > 2]

def max_qr(L):
    """Largest prime p such that L is a QR of all odd primes <= p."""
    last = 2
    for q in ODD:
        if pow(L, (q - 1) // 2, q) != 1:
            return last
        last = q
    return last

def valid(L, p):
    return L % 8 == 1 and math.isqrt(L) ** 2 != L and max_qr(L) >= p

def one_edit_variants(t):
    c = set()
    for i in range(len(t)):
        for d in "0123456789":
            c.add(t[:i] + d + t[i + 1:])
            c.add(t[:i] + d + t[i:])
        c.add(t[:i] + t[i + 1:])
    for d in "0123456789":
        c.add(t + d)
    for i, j in itertools.combinations(range(len(t)), 2):
        s = list(t); s[i], s[j] = s[j], s[i]; c.add("".join(s))
    c.discard(t)
    return [int(x) for x in c if x and x[0] != "0"]

src = open(sys.argv[1]).read()
table = [(int(p), int(v)) for p, v in
         re.findall(r'\{\s*(\d+),\s*to_uint128\("(\d+)"\)\s*\}', src)]
print("entries:", len(table))
bad = 0
for i, (p, L) in enumerate(table):
    if p == 2:
        ok = (L == 17)  # smallest non-square n = 1 (mod 8)
    else:
        ok = valid(L, p)
        if i + 1 < len(table) and table[i + 1][1] != L and max_qr(L) > p:
            ok = False
    if i > 0 and L < table[i - 1][1]:
        ok = False
    if ok:
        continue
    bad += 1
    lo = max(v for q, v in table if q < p)
    hi = min((v for q, v in table if q > p and v != L), default=10**40)
    fixes = sorted(v for v in one_edit_variants(str(L))
                   if lo < v <= hi and valid(v, p))
    print(f"p = {p}: {L} violates the definition "
          f"(L mod 8 = {L % 8}, QR of all odd q <= {max_qr(L)}); "
          f"valid one-edit corrections: {fixes}")
print("violations:", bad)
