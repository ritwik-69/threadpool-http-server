#pragma once
#include <chrono>
#include <string_view>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#endif

namespace net {
#ifdef _WIN32
using Handle = SOCKET;
constexpr Handle invalid = INVALID_SOCKET;
#else
using Handle = int;
constexpr Handle invalid = -1;
#endif
using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;

struct Runtime {
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
};

class Socket {
    Handle fd_;
public:
    explicit Socket(Handle fd = invalid) noexcept : fd_(fd) {}
    ~Socket();
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&& other) noexcept;
    explicit operator bool() const { return fd_ != invalid; }
    Handle get() const { return fd_; }

    static Socket listen(unsigned short& port);
    Socket accept_client() const;
    // Positive byte count, zero for disconnect/error, -1 for deadline.
    int read(char* data, int capacity, Deadline until) const;
    bool write(std::string_view data, Deadline until) const;
};
}
