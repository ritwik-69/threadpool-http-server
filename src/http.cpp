#include "http.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>

namespace http {
namespace {
bool token(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isalnum(c) || std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos;
    });
}

std::string_view trim(std::string_view s) {
    const auto pos = s.find_first_not_of(" \t");
    if (pos == s.npos) return {};
    return s.substr(pos, s.find_last_not_of(" \t") - pos + 1);
}

const char* reason(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 417: return "Expectation Failed";
        case 431: return "Request Header Fields Too Large";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        case 505: return "HTTP Version Not Supported";
        default: return "Internal Server Error";
    }
}
}

int parse(std::string_view h, Request& r) {
    r = {};
    if (h.size() > max_headers) return 431;
    if (h.size() < 4 || h.substr(h.size()-4) != "\r\n\r\n") return 400;
    auto line = h.substr(0, h.find("\r\n"));
    h.remove_prefix(line.size()+2);
    const auto a = line.find(' ');
    if (a == line.npos || !token(line.substr(0, a))) return 400;
    r.method = line.substr(0, a);
    const auto b = line.find(' ', a+1);
    if (b == line.npos) return 400;
    auto target = line.substr(a+1, b-a-1);
    if (target.empty() || target.front() != '/' || target.find('#') != target.npos ||
        std::any_of(target.begin(), target.end(), [](unsigned char c){ return c <= 32 || c >= 127; }))
        return 400;
    r.path = target.substr(0, target.find('?'));
    if (line.substr(b+1) != "HTTP/1.1") return 505;

    bool host = false, length = false, transfer = false;
    while (h != "\r\n") {
        auto field = h.substr(0, h.find("\r\n"));
        h.remove_prefix(field.size()+2);
        auto colon = field.find(':');
        if (colon == field.npos || !token(field.substr(0, colon))) return 400;
        std::string name(field.substr(0, colon));
        for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
        auto value = trim(field.substr(colon+1));
        for (unsigned char c : value)
            if ((c < 32 && c != '\t') || c == 127) return 400;
        if (name == "host") {
            if (host || value.empty() || value.find_first_of(" \t,") != value.npos) return 400;
            host = true;
        } else if (name == "content-length") {
            if (length || value.empty()) return 400;
            length = true;
            auto end = value.data()+value.size();
            auto result = std::from_chars(value.data(), end, r.length);
            if (result.ec != std::errc{} || result.ptr != end) return 400;
            if (r.length > max_body) return 413;
        } else if (name == "transfer-encoding") {
            transfer = true;
        } else if (name == "expect") return 417;
    }
    if (!host || (transfer && length)) return 400;
    if (transfer) return 501;
    if (r.method == "POST" && !length) return 411;
    return 0;
}

std::string response(int status, std::string_view body, bool head,
                     std::string_view type, std::string_view allow) {
    if (body.empty() && status >= 400) body = reason(status);
    std::string out = "HTTP/1.1 " + std::to_string(status) + " " + reason(status);
    out += "\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\nContent-Type: ";
    out += type;
    if (!allow.empty()) {
        out += "\r\nAllow: ";
        out += allow;
    }
    out += "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    if (!head) out += body;
    return out;
}
}
