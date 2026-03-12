#pragma once
#include <string>
#include <sstream>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

struct HttpResponse {
    int         status_code = 0;
    std::string body;
    bool        ok          = false;
};

class SimpleHttp {
public:
    SimpleHttp(const std::string& host, int port, int timeout_s = 3)
        : host_(host), port_(port), timeout_(timeout_s) {}

    HttpResponse get(const std::string& path) {
        std::ostringstream r;
        r << "GET " << path << " HTTP/1.1\r\n"
          << "Host: " << host_ << "\r\nAccept: application/json\r\nConnection: close\r\n\r\n";
        return send(r.str());
    }

    HttpResponse post(const std::string& path, const std::string& json) {
        std::ostringstream r;
        r << "POST " << path << " HTTP/1.1\r\n"
          << "Host: " << host_ << "\r\nContent-Type: application/json\r\n"
          << "Content-Length: " << json.size() << "\r\nConnection: close\r\n\r\n" << json;
        return send(r.str());
    }

private:
    std::string host_;
    int port_, timeout_;

    HttpResponse send(const std::string& raw) {
        HttpResponse resp;
        int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return resp;

        struct timeval tv{timeout_, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port   = htons(port_);
        inet_pton(AF_INET, host_.c_str(), &addr.sin_addr);

        if (::connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
            ::close(fd); return resp;
        }

        ::write(fd, raw.c_str(), raw.size());

        std::string buf;
        char tmp[4096];
        ssize_t n;
        while ((n = ::read(fd, tmp, sizeof(tmp)-1)) > 0) {
            tmp[n] = '\0';
            buf.append(tmp, n);
        }
        ::close(fd);

        auto hdr_end = buf.find("\r\n\r\n");
        if (hdr_end != std::string::npos) {
            auto sp1 = buf.find(' ');
            if (sp1 != std::string::npos) {
                try { resp.status_code = std::stoi(buf.substr(sp1+1, 3)); } catch(...) {}
            }
            resp.body = buf.substr(hdr_end + 4);
            resp.ok   = (resp.status_code >= 200 && resp.status_code < 300);
        }
        return resp;
    }
};