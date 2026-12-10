#include "http.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

namespace nest::http {

Response Response::json(int status, const std::string& body) {
    Response r;
    r.status = status;
    r.contentType = "application/json; charset=utf-8";
    r.body = body;
    return r;
}

Response Response::text(int status, const std::string& body, const std::string& type) {
    Response r;
    r.status = status;
    r.contentType = type;
    r.body = body;
    return r;
}

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

std::string statusReason(int status) {
    switch (status) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 500: return "Internal Server Error";
        default: return "OK";
    }
}

bool recvAll(int fd, std::string& buf, size_t want) {
    while (buf.size() < want) {
        char chunk[8192];
        ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) return false;
        buf.append(chunk, (size_t)n);
    }
    return true;
}

} // namespace

Response serveStaticFile(const std::string& webRoot, const std::string& pathIn) {
    std::string rel = pathIn;
    size_t q = rel.find('?');
    if (q != std::string::npos) rel = rel.substr(0, q);
    if (rel.empty() || rel == "/") rel = "/index.html";
    if (rel[0] == '/') rel.erase(rel.begin());
    if (rel.find("..") != std::string::npos) return Response::text(404, "not found");
    for (char c : rel) {
        if (!(std::isalnum((unsigned char)c) || c == '/' || c == '.' ||
              c == '_' || c == '-' )) {
            return Response::text(404, "not found");
        }
    }

    std::string full = webRoot;
    if (!full.empty() && full.back() != '/') full.push_back('/');
    full += rel;

    struct stat st;
    if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        return Response::text(404, "not found");

    std::ifstream in(full, std::ios::binary);
    if (!in) return Response::text(404, "not found");
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string body = ss.str();

    std::string type = "application/octet-stream";
    auto endsWith = [&](const std::string& ext) {
        return rel.size() >= ext.size() &&
               toLower(rel.substr(rel.size() - ext.size())) == ext;
    };
    if (endsWith(".html")) type = "text/html; charset=utf-8";
    else if (endsWith(".js")) type = "text/javascript; charset=utf-8";
    else if (endsWith(".css")) type = "text/css; charset=utf-8";
    else if (endsWith(".json")) type = "application/json; charset=utf-8";
    else if (endsWith(".svg")) type = "image/svg+xml";
    else if (endsWith(".png")) type = "image/png";
    else if (endsWith(".ico")) type = "image/x-icon";

    return Response::text(200, body, type);
}

Server::Server(Handler handler, std::string webRoot)
    : handler_(std::move(handler)), webRoot_(std::move(webRoot)) {}

bool Server::start(uint16_t port) {
    listenFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listenFd_ < 0) {
        std::cerr << "socket failed: " << std::strerror(errno) << "\n";
        return false;
    }
    int opt = 1;
    setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (::bind(listenFd_, (sockaddr*)&addr, sizeof(addr)) != 0) {
        std::cerr << "bind " << port << " failed: " << std::strerror(errno) << "\n";
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }
    if (::listen(listenFd_, 64) != 0) {
        std::cerr << "listen failed: " << std::strerror(errno) << "\n";
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }
    running_ = true;
    std::cout << "nest table server listening on http://127.0.0.1:" << port
              << " (web root: " << webRoot_ << ")\n";
    return true;
}

void Server::serve() {
    while (running_) {
        sockaddr_in client{};
        socklen_t clen = sizeof(client);
        int fd = ::accept(listenFd_, (sockaddr*)&client, &clen);
        if (fd < 0) {
            if (running_) std::cerr << "accept failed: " << std::strerror(errno) << "\n";
            continue;
        }
        std::thread([this, fd]() {
            handleConnection(fd);
            ::close(fd);
        }).detach();
    }
}

void Server::stop() {
    running_ = false;
    if (listenFd_ >= 0) {
        ::shutdown(listenFd_, SHUT_RDWR);
        ::close(listenFd_);
        listenFd_ = -1;
    }
}

void Server::handleConnection(int fd) {
    std::string raw;
    char chunk[8192];
    size_t headerEnd = std::string::npos;
    while (headerEnd == std::string::npos && raw.size() < 1 << 20) {
        ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) return;
        raw.append(chunk, (size_t)n);
        headerEnd = raw.find("\r\n\r\n");
    }
    if (headerEnd == std::string::npos) return;

    std::string head = raw.substr(0, headerEnd);
    std::string body = raw.substr(headerEnd + 4);

    std::istringstream hs(head);
    std::string requestLine;
    if (!std::getline(hs, requestLine)) return;
    if (!requestLine.empty() && requestLine.back() == '\r') requestLine.pop_back();

    Request req;
    {
        std::istringstream rl(requestLine);
        rl >> req.method >> req.target;
    }
    size_t q = req.target.find('?');
    req.path = q == std::string::npos ? req.target : req.target.substr(0, q);

    std::string line;
    long contentLength = 0;
    while (std::getline(hs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = toLower(line.substr(0, colon));
        std::string val = line.substr(colon + 1);
        size_t sp = val.find_first_not_of(" \t");
        if (sp != std::string::npos) val = val.substr(sp);
        req.headers[key] = val;
        if (key == "content-length") contentLength = std::stol(val);
    }
    if ((long)body.size() < contentLength) {
        if (!recvAll(fd, body, (size_t)contentLength)) return;
    }
    if (contentLength > 0) body.resize((size_t)contentLength);
    req.body = std::move(body);

    Response resp;
    try {
        resp = handler_(req);
    } catch (const std::exception& e) {
        resp = Response::json(500, std::string("{\"error\":\"") + e.what() + "\"}");
    }

    std::ostringstream out;
    out << "HTTP/1.1 " << resp.status << " " << statusReason(resp.status) << "\r\n";
    out << "Content-Type: " << resp.contentType << "\r\n";
    out << "Content-Length: " << resp.body.size() << "\r\n";
    out << "Connection: close\r\n";
    out << "Access-Control-Allow-Origin: *\r\n";
    for (const auto& [k, v] : resp.headers)
        out << k << ": " << v << "\r\n";
    out << "\r\n";
    out << resp.body;
    std::string wire = out.str();
    size_t sent = 0;
    while (sent < wire.size()) {
        ssize_t n = ::send(fd, wire.data() + sent, wire.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) break;
        sent += (size_t)n;
    }
}

} // namespace nest::http
