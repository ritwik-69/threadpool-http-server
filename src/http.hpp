#pragma once
#include <string>
#include <string_view>

namespace http {
constexpr std::size_t max_headers = 16 * 1024;
constexpr std::size_t max_body = 1024 * 1024;

struct Request {
    std::string method, path, body;
    std::size_t length = 0;
};

// Input includes the blank line after headers. Zero means ready to read the body.
int parse(std::string_view headers, Request& request);
std::string response(int status, std::string_view body = {}, bool head = false,
                     std::string_view type = "text/plain; charset=utf-8",
                     std::string_view allow = {});
}
