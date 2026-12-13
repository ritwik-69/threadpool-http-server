#include "http.hpp"
#include "queue.hpp"
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)

int main() {
    http::Request r;
    CHECK(http::parse("GET /health?abc HTTP/1.1\r\nhOsT: localhost\r\n\r\n", r) == 0);
    CHECK(r.path == "/health" && r.method == "GET");
    CHECK(http::parse("GET / HTTP/1.1\r\n\r\n", r) == 400);
    CHECK(http::parse("GET / HTTP/1.0\r\nHost: a\r\n\r\n", r) == 505);
    auto post = [&](std::string h) {
        return http::parse("POST /echo HTTP/1.1\r\nHost: a\r\n" + h + "\r\n\r\n", r);
    };
    CHECK(post("Content-Length: 10") == 0 && r.length == 10);
    CHECK(post("Content-Length: -3") == 400);
    CHECK(post("Content-Length: 1x") == 400);
    CHECK(post("Content-Length: 1048577") == 413);
    CHECK(post("Content-Length: 0\r\nContent-Length: 0") == 400);
    CHECK(post("Content-Length: 0\r\nTransfer-Encoding: chunked") == 400);
    CHECK(post("Transfer-Encoding: chunked") == 501);
    CHECK(post("Host: b") == 400);
    CHECK(post("Invalid Name: a") == 400);
    CHECK(post("Expect: 100-continue") == 417);
    CHECK(post("X: a") == 411);
    CHECK(post("X: " + std::string(17000, 'a')) == 431);
    CHECK(http::response(200, "hello", true).find("Content-Length: 5\r\n\r\nhello") == std::string::npos);

    BoundedQueue<std::unique_ptr<int>> q(1);
    CHECK(q.try_push(std::make_unique<int>(7)));
    auto second = std::make_unique<int>(8);
    CHECK(!q.try_push(std::move(second)) && *second == 8);
    q.close();
    CHECK(**q.pop() == 7);
    CHECK(!q.pop() && !q.try_push(std::move(second)));
    BoundedQueue<int> waiting(1);
    std::thread worker([&] { CHECK(!waiting.pop()); });
    waiting.close();
    worker.join();
    std::cout << "HTTP and queue checks passed\n";
}
