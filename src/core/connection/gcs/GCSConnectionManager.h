#pragma once

#include <memory>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <iostream>
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"

class GCSConnectionManager {
public:
    GCSConnectionManager(int port, EventBus& bus) : _port(port), bus(bus) {}

    ~GCSConnectionManager() {
        if (_server_fd != -1) {
            close(_server_fd);
        }
    }

    bool start() {
        _server_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (_server_fd == -1) {
            return false;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = INADDR_ANY;
        address.sin_port = htons(_port);

        if (bind(_server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
            return false;
        }

        if (listen(_server_fd, 1) < 0) {
            return false;
        }

        std::cout << "GCSConnectionManager: Waiting for connection on port " << _port << "...\n";

        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        _client_fd = accept(_server_fd, (struct sockaddr*)&client_addr, &client_len);
        if (_client_fd < 0) {
            perror("GCSConnectionManager: accept failed");
            return false;
        }

        std::cout << "GCSConnectionManager: Client connected!\n";

        return true;
    }

    void sendData(const std::string& data) {
        if (_client_fd != -1) {
            send(_client_fd, data.c_str(), data.size(), 0);
        }
    }
    
    void receiveData() {
        if (_client_fd != -1) {
            char buffer[1024] = {0};
            int valread = read(_client_fd, buffer, 1024);
            if (valread > 0) {
                std::cout << "GCSConnectionManager: Received: " << std::string(buffer, valread) << "\n";
                bus.publish(GCSDataReceivedEvent{std::string(buffer, valread)});
            }
        }
    }

private:
    int _port = 1410;
    int _server_fd = -1;
    int _client_fd = -1;
    EventBus& bus;
};