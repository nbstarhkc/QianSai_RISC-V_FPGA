"""Host A/B: boss Q(double) vs the new integer Qd for integer-argument sites."""
import numpy as np

FIX_ONE = 1 << 48


def old_q(num, den):
    v = np.float64(num) / np.float64(den)
    return int(np.float64(v * np.float64(281474976710656.0)))


def new_qd(num, den):
    if den == 0:
        return 0
    neg = (num < 0) != (den < 0)
    q = (abs(num) * FIX_ONE) // abs(den)
    return -q if neg else q


def main():
    rng = np.random.default_rng(20261022)
    bad = 0
    n = 500_000
    for _ in range(n):
        den = int(rng.choice([8, 256, 10000, 1, 3, 7, 1000000]))
        num = int(rng.integers(-24_000_000, 24_000_001))
        a = old_q(num, den)
        b = new_qd(num, den)
        if a != b:
            bad += 1
            if bad <= 5:
                print("BAD", num, den, a, b)
    print(f"samples={n} bad={bad}")
    print("PASS" if bad == 0 else "FAIL")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
