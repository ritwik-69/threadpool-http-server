#include "socket.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace net {
namespace {
#ifdef _WIN32
using Length = int;
int last_error() { return WSAGetLastError(); }
bool transient() {
    int e = last_error();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
}
bool nonblocking(Handle fd) {
    u_long mode = 1;
    return ioctlsocket(fd, FIONBIO, &mode) == 0;
}
#else
using Length = socklen_t;
int last_error() { return errno; }
bool transient() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool nonblocking(Handle fd) {
    int flags = fcntl(fd, F_GETFL);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

[[noreturn]] void fail(const char* operation) {
    int code = last_error();
    throw std::runtime_error(std::string(operation) + " failed, socket error " + std::to_string(code));
}

// Poll avoids the POSIX select() descriptor limit. Never reset a deadline on partial I/O.
bool ready(Handle fd, bool writing, Deadline until) {
    for (;;) {
        auto left = std::chrono::ceil<std::chrono::milliseconds>(until - Clock::now()).count();
        if (left <= 0) return false;
#ifdef _WIN32
        WSAPOLLFD p{fd, short(writing ? POLLWRNORM : POLLRDNORM), 0};
        int n = WSAPoll(&p, 1, int(left));
#else
        pollfd p{fd, short(writing ? POLLOUT : POLLIN), 0};
        int n = poll(&p, 1, int(left));
#endif
        if (n >= 0) return n > 0;
        if (!transient()) fail("poll");
    }
}
}

Runtime::Runtime() {
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("Winsock unavailable");
#endif
}
Runtime::~Runtime() {
#ifdef _WIN32
    WSACleanup();
#endif
}
Socket::Socket(Socket&& other) noexcept : fd_(std::exchange(other.fd_, invalid)) {}
Socket::~Socket() {
    if (fd_ == invalid) return;
#ifdef _WIN32
    closesocket(fd_);
#else
    close(fd_);
#endif
}

Socket Socket::listen(unsigned short& port) {
    Socket s(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s) fail("socket");
    int on = 1;
#ifdef _WIN32
    if (setsockopt(s.fd_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&on), sizeof(on))) fail("setsockopt");
#else
    if (setsockopt(s.fd_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on))) fail("setsockopt");
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    auto* addr = reinterpret_cast<sockaddr*>(&address);
    if (::bind(s.fd_, addr, sizeof(address))) fail("bind");
    if (::listen(s.fd_, SOMAXCONN)) fail("listen");
    if (!nonblocking(s.fd_)) fail("nonblocking");
    Length len = sizeof(address);
    if (getsockname(s.fd_, addr, &len)) fail("getsockname");
    port = ntohs(address.sin_port);
    return s;
}

Socket Socket::accept_client() const {
    if (!ready(fd_, false, Clock::now() + std::chrono::milliseconds(100))) return Socket{};
    Socket client(::accept(fd_, nullptr, nullptr));
    if (!client) {
        if (transient()) return Socket{};
        fail("accept");
    }
    if (!nonblocking(client.fd_)) fail("nonblocking");
    return client;
}

int Socket::read(char* data, int capacity, Deadline until) const {
    while (ready(fd_, false, until)) {
        int n = int(recv(fd_, data, capacity, 0));
        if (n >= 0) return n;
        if (!transient()) return 0;
    }
    return -1;
}

bool Socket::write(std::string_view data, Deadline until) const {
    while (!data.empty()) {
        if (!ready(fd_, true, until)) return false;
#ifdef _WIN32
        constexpr int flags = 0;
#else
        constexpr int flags = MSG_NOSIGNAL;
#endif
        int n = int(send(fd_, data.data(), int(data.size()), flags));
        if (n < 0 && transient()) continue;
        if (n <= 0) return false;
        data.remove_prefix(std::size_t(n));
    }
    return true;
}
}
