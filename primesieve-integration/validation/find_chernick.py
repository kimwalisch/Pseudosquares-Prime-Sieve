# Chernick Carmichael numbers n = (6k+1)(12k+1)(18k+1) < 2^64 with
# all prime factors > 10^5 and n = 1 (mod 8)
def is_prime(n):
    if n < 2: return False
    for p in (2,3,5,7,11,13,17,19,23,29,31,37):
        if n % p == 0: return n == p
    d, s = n - 1, 0
    while d % 2 == 0: d //= 2; s += 1
    for a in (2,3,5,7,11,13,17,19,23,29,31,37):
        x = pow(a, d, n)
        if x in (1, n - 1): continue
        for _ in range(s - 1):
            x = x * x % n
            if x == n - 1: break
        else: return False
    return True
out = []
k = 20000
while len(out) < 4:
    a, b, c = 6*k+1, 12*k+1, 18*k+1
    n = a * b * c
    if n >= 2**64: break
    if n % 8 == 1 and is_prime(a) and is_prime(b) and is_prime(c):
        out.append((n, a, b, c))
    k += 1
for t in out: print(*t)
