"""Exercise the built executable through its stdin/CSV interface."""

import random
import subprocess
import sys


def run(binary, data, workers=4, mode="query", check=True):
    return subprocess.run(
        [binary, mode, str(workers)], input=data, capture_output=True,
        text=True, check=check, timeout=15,
    )


def verify(binary, case):
    if case == "cycle":
        assert run(binary, "3 3 0\n0 1\n1 2\n2 0\n").stdout == "vertex,hops\n0,0\n1,1\n2,2\n"
    elif case == "disconnected":
        assert run(binary, "5 2 0\n0 1\n3 4\n").stdout == "vertex,hops\n0,0\n1,1\n"
    elif case == "duplicate":
        assert run(binary, "3 4 0\n0 2\n0 1\n0 1\n2 1\n").stdout == "vertex,hops\n0,0\n1,1\n2,1\n"
    elif case == "invalid":
        for data in ("", "2 0 2\n", "2 1 0\n0 3\n", "2 1 0\n", "2 0 0\n0 1\n"):
            result = run(binary, data, check=False)
            assert result.returncode == 1 and result.stderr and not result.stdout
        assert run(binary, "1 0 0\n", workers=0, check=False).returncode == 1
    elif case == "equality":
        rng = random.Random(42)
        edges = "\n".join(f"{rng.randrange(120)} {rng.randrange(120)}" for _ in range(450))
        for source in (0, 17, 60, 119, 120):
            data = f"121 450 {source}\n{edges}\n"
            expected = run(binary, data, mode="serial").stdout
            for workers in (1, 2, 4, 8):
                assert run(binary, data, workers=workers).stdout == expected
    else:
        raise ValueError(case)


if __name__ == "__main__":
    verify(*sys.argv[1:])
