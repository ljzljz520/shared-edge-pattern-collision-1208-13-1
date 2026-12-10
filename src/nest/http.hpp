#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace nest::http {

struct Request {
    std::string method;
    std::string target;
    std::string path;
    std::map<std::string, std::string> headers;
    std::string body;
};

struct Response {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
    std::map<std::string, std::string> headers;

    static Response json(int status, const std::string& body);
    static Response text(int status, const std::string& body,
                         const std::string& type = "text/plain; charset=utf-8");
};

using Handler = std::function<Response(const Request&)>;

Response serveStaticFile(const std::string& webRoot, const std::string& path);

class Server {
public:
    Server(Handler handler, std::string webRoot);
    bool start(uint16_t port);
    void serve();
    void stop();

private:
    void handleConnection(int fd);

    Handler handler_;
    std::string webRoot_;
    int listenFd_ = -1;
    volatile bool running_ = false;
};

} // namespace nest::http
