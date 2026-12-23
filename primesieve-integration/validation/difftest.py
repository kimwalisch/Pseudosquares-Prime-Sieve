import random, subprocess, os, sys
B = sys.argv[1]
random.seed(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
N = int(sys.argv[3]) if len(sys.argv) > 3 else 200
MAX = 2**64 - 1
def run(mode, args):
    env = dict(os.environ, PSS_MODE=mode)
    out = subprocess.run([B] + args, env=env, capture_output=True, text=True, check=True).stdout
    return "\n".join(l for l in out.splitlines() if not l.startswith("Seconds"))
fails = 0
for t in range(N):
    e = random.choice([10, 11, 12, 13, 15, 17, 18, 19])
    x = random.randrange(10**e, min(10**(e+1), MAX))
    d = random.choice([0, 1, 10, 100, 1000, 10**4, 10**5, 10**6])
    d = random.randrange(0, d + 1)
    if random.random() < 0.15:  # near 2^64
        x = MAX - random.randrange(0, 10**6)
    stop = min(x + d, MAX)
    args = [str(x), str(stop), "-c123456", "-t1", "--no-status"]
    a, b = run("force", args), run("off", args)
    pargs = [str(x), str(stop), "-p", "-t1"]
    pa, pb = run("force", pargs), run("off", pargs)
    k = random.randint(2, 6)
    kargs = [str(x), str(stop), "-p%d" % k, "-t1"]
    ka, kb = run("force", kargs), run("off", kargs)
    if a != b or pa != pb or ka != kb:
        fails += 1
        print("MISMATCH", x, stop, repr(a), repr(b), pa == pb, ka == kb)
print("tests:", N, "failures:", fails)
