"""Closed-loop HTTP benchmark. Uses a fresh TCP connection per request."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from http.client import HTTPConnection
from math import ceil
from time import perf_counter


def fetch(port):
    conn = HTTPConnection("127.0.0.1", port, timeout=6)
    start = perf_counter()
    try:
        conn.request("GET", "/health")
        response = conn.getresponse()
        if response.status == 200 and response.read().strip() == b'{"ok":true}':
            return (perf_counter()-start)*1000
    except OSError:
        pass
    finally:
        conn.close()
    return None


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("--port", type=int, default=8080)
    cli.add_argument("-n", type=int, default=1000)
    cli.add_argument("-c", type=int, default=16)
    args = cli.parse_args()
    if args.n < 1 or not 1 <= args.c <= 256:
        cli.error("use n >= 1 and 1 <= c <= 256")
    with ThreadPoolExecutor(args.c) as pool:
        list(pool.map(fetch, [args.port] * args.c))
        start = perf_counter()
        samples = list(pool.map(fetch, [args.port] * args.n))
        elapsed = perf_counter()-start
    times = sorted(t for t in samples if t is not None)
    print(f"clients={args.c} success={len(times)}/{args.n} seconds={elapsed:.3f} requests/s={len(times)/elapsed:.1f}")
    for p in [50, 95, 99]:
        if times:
            print(f"p{p}={times[ceil(len(times)*p/100)-1]:.2f} ms")
    if len(times) != args.n:
        raise SystemExit(1)
