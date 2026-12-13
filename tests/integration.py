"""Black-box TCP tests. Each server uses its own ephemeral loopback port."""
import concurrent.futures
import contextlib
import http.client
import json
import os
import socket
import subprocess
import sys
import time


@contextlib.contextmanager
def server(workers=4, queue=64, timeout=3000):
    args = [sys.argv[1], "--port", "0", "--workers", str(workers),
            "--queue", str(queue), "--timeout-ms", str(timeout)]
    proc = subprocess.Popen(args, stdout=subprocess.PIPE, text=True)
    try:
        line = proc.stdout.readline().strip()
        assert line.startswith("Listening on "), line
        yield ("127.0.0.1", int(line.rsplit(":", 1)[1]))
    finally:
        proc.terminate()
        proc.wait(timeout=6)
        if os.name != "nt":
            assert proc.returncode == 0


def read_response(sock):
    response = http.client.HTTPResponse(sock)
    response.begin()
    return response.status, response.read()


def exchange(addr, body):
    with socket.create_connection(addr, timeout=5) as sock:
        header = f"POST /echo HTTP/1.1\r\nHost: test\r\nContent-Length: {len(body)}\r\n\r\n"
        sock.sendall(header.encode() + body)
        assert read_response(sock) == (200, body)


with server() as address:
    for method, path, status in [("GET", "/health", 200), ("HEAD", "/", 200),
                                 ("GET", "/missing", 404), ("GET", "/echo", 405),
                                 ("GET", "/metrics", 200)]:
        conn = http.client.HTTPConnection(*address, timeout=4)
        conn.request(method, path)
        res = conn.getresponse()
        data = res.read()
        assert res.status == status
        if method == "HEAD":
            assert data == b"" and int(res.getheader("Content-Length")) > 0
        if status == 405:
            assert res.getheader("Allow") == "POST"
        if path == "/metrics":
            assert json.loads(data)["completed"] >= 4
        conn.close()

    with socket.create_connection(address, timeout=3) as s:
        for piece in [b"POST /echo HTTP/1.1\r\nHost: test\r\nContent-Length: 4\r\n\r",
                      b"\na", b"b\x00c"]:
            s.sendall(piece)
            time.sleep(0.01)
        assert read_response(s) == (200, b"ab\x00c")
    exchange(address, bytes(range(256)) * 4096)
    with concurrent.futures.ThreadPoolExecutor(16) as clients:
        list(clients.map(lambda n: exchange(address, str(n).encode() * 500), range(128)))

with server(workers=1, queue=1, timeout=1200) as address:
    with contextlib.ExitStack() as stack:
        def connect():
            return stack.enter_context(socket.create_connection(address, timeout=4))
        slow = connect()
        slow.sendall(b"GET / HTTP/1.1\r\n")
        time.sleep(0.1)
        queued = connect()
        queued.sendall(b"GET /health HTTP/1.1\r\nHost: test\r\n\r\n")
        time.sleep(0.1)
        overflow = connect()
        assert read_response(overflow)[0] == 503
        slow.sendall(b"Host: test\r\n\r\n")
        assert read_response(slow)[0] == 200
        assert read_response(queued)[0] == 200
        idle = connect()
        assert read_response(idle)[0] == 408
        exchange(address, b"recovered")
print("Routes, fragmentation, concurrency, overload and deadlines passed")
