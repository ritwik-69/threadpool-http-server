#include "http.hpp"
#include "queue.hpp"
#include "socket.hpp"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <csignal>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using net::Clock;

namespace {
volatile std::sig_atomic_t stopping = 0;
void stop(int) { stopping = 1; }

struct Job {
    net::Socket socket;
    net::Deadline deadline;
};

struct Stats {
    std::atomic_uint64_t accepted{0}, completed{0}, rejected{0}, errors{0}, active{0};

    std::string json(std::size_t queued) const {
        return "{\"accepted\":" + std::to_string(accepted.load()) +
               ",\"active\":" + std::to_string(active.load()) +
               ",\"queued\":" + std::to_string(queued) +
               ",\"completed\":" + std::to_string(completed.load()) +
               ",\"rejected\":" + std::to_string(rejected.load()) +
               ",\"errors\":" + std::to_string(errors.load()) + "}\n";
    }
};

int receive(const Job& job, http::Request& request) {
    std::string input;
    char buf[4096];
    std::size_t boundary = 0;
    for (;;) {
        int n = job.socket.read(buf, sizeof(buf), job.deadline);
        if (n <= 0) return n < 0 ? 408 : 400;
        // Only the last three bytes can overlap a new four-byte delimiter.
        auto start = input.size() > 3 ? input.size() - 3 : 0;
        input.append(buf, std::size_t(n));
        boundary = input.find("\r\n\r\n", start);
        if (boundary != input.npos) break;
        if (input.size() >= http::max_headers) return 431;
    }
    boundary += 4;
    if (int error = http::parse(std::string_view(input).substr(0, boundary), request))
        return error;
    request.body = input.substr(boundary, request.length);
    while (request.body.size() < request.length) {
        auto remaining = request.length - request.body.size();
        int n = job.socket.read(buf, int(std::min(remaining, sizeof(buf))), job.deadline);
        if (n <= 0) return n < 0 ? 408 : 400;
        request.body.append(buf, std::size_t(n));
    }
    return 0;
}

std::string route(const http::Request& r, const Stats& stats, std::size_t queued, int& status) {
    bool head = r.method == "HEAD";
    if (status) return http::response(status, {}, head);
    status = 200;
    if (r.path == "/echo") {
        if (r.method == "POST")
            return http::response(200, r.body, false, "application/octet-stream");
        status = 405;
        return http::response(status, {}, head, "text/plain", "POST");
    }
    if (r.path != "/" && r.path != "/health" && r.path != "/metrics") {
        status = 404;
        return http::response(status, {}, head);
    }
    if (!head && r.method != "GET") {
        status = 405;
        return http::response(status, {}, false, "text/plain", "GET, HEAD");
    }
    if (r.path == "/health") return http::response(200, "{\"ok\":true}\n", head, "application/json");
    if (r.path == "/metrics") return http::response(200, stats.json(queued), head, "application/json");
    return http::response(200, "Thread pool HTTP server\nGET /health\nGET /metrics\nPOST /echo\n", head);
}

class Pool {
    BoundedQueue<Job> pending_;
    Stats stats_;
    std::vector<std::thread> threads_;

    void work() {
        while (auto job = pending_.pop()) {
            ++stats_.active;
            try {
                http::Request request;
                int status = receive(*job, request);
                auto reply = route(request, stats_, pending_.size(), status);
                // Expired requests still get a brief opportunity to receive a 408.
                auto until = status == 408 ? Clock::now() + 20ms : job->deadline;
                if (!job->socket.write(reply, until) || status >= 400) ++stats_.errors;
            } catch (const std::exception&) {
                ++stats_.errors;
            }
            --stats_.active;
            ++stats_.completed;
        }
    }

    void drain() {
        pending_.close();
        for (auto& t : threads_) t.join();
    }

public:
    Pool(unsigned workers, unsigned capacity) : pending_(capacity) {
        try {
            for (unsigned i = 0; i < workers; ++i)
                threads_.emplace_back(&Pool::work, this);
        } catch (...) {
            drain();
            throw;
        }
    }
    ~Pool() { drain(); }

    void submit(Job job) {
        ++stats_.accepted;
        if (!pending_.try_push(std::move(job))) {
            ++stats_.rejected;
            job.socket.write(http::response(503), Clock::now() + 5ms);
        }
    }
};

unsigned number(std::string_view value, unsigned low, unsigned high) {
    unsigned n = 0;
    auto end = value.data() + value.size();
    auto result = std::from_chars(value.data(), end, n);
    if (result.ec != std::errc{} || result.ptr != end || n < low || n > high)
        throw std::invalid_argument("invalid numeric argument: " + std::string(value));
    return n;
}
}

int main(int argc, char** argv) try {
    unsigned short port = 8080;
    unsigned workers = 4, capacity = 128, timeout = 5000;
    for (int i = 1; i < argc; ++i) {
        std::string_view key(argv[i]);
        if (key == "--help") {
            std::cout << "server [--port 8080] [--workers 4] [--queue 128] [--timeout-ms 5000]\n";
            return 0;
        }
        if (++i >= argc) throw std::invalid_argument("missing value");
        if (key == "--port") port = static_cast<unsigned short>(number(argv[i], 0, 65535));
        else if (key == "--workers") workers = number(argv[i], 1, 256);
        else if (key == "--queue") capacity = number(argv[i], 1, 4096);
        else if (key == "--timeout-ms") timeout = number(argv[i], 50, 60000);
        else throw std::invalid_argument("unknown option: " + std::string(key));
    }

    net::Runtime runtime;
    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    auto listener = net::Socket::listen(port);
    Pool pool(workers, capacity);
    std::cout << "Listening on http://127.0.0.1:" << port << std::endl;
    while (!stopping) {
        auto client = listener.accept_client();
        if (client) pool.submit({std::move(client), Clock::now()+std::chrono::milliseconds(timeout)});
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << "server: " << e.what() << '\n';
    return 1;
}
