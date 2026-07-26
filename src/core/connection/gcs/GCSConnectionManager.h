#pragma once

#include <memory>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>
#include <iostream>
#include <atomic>
#include <cstring>
#include <cerrno>
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"

class GCSConnectionManager {
public:
    GCSConnectionManager(int port, EventBus& bus) : _port(port), bus(bus) {}

    ~GCSConnectionManager() {
        if (_server_fd != -1) {
            close(_server_fd);
        }
        if (_client_fd != -1) {
            close(_client_fd);
        }
    }

    bool start() {
        if (_server_fd == -1) {
            _server_fd = socket(AF_INET, SOCK_STREAM, 0);
            if (_server_fd == -1) {
                perror("GCSConnectionManager: socket failed");
                return false;
            }

            // SO_REUSEADDR - port'u hemen yeniden kullanabilmek için
            int opt = 1;
            setsockopt(_server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = INADDR_ANY;
            address.sin_port = htons(_port);

            // bind/listen hatasinda soketi kapatip _server_fd'yi sifirlamak
            // sart: aksi halde sonraki denemeler bu blogu atlar ve dinlemeyen
            // bir soket uzerinde sonsuza dek "accept: Invalid argument" doner,
            // port bosalsa bile asla toparlanmaz.
            if (bind(_server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
                perror("GCSConnectionManager: bind failed");
                closeServerSocket();
                return false;
            }

            if (listen(_server_fd, 1) < 0) {
                perror("GCSConnectionManager: listen failed");
                closeServerSocket();
                return false;
            }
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
        _is_connected = true;

        int flags = fcntl(_client_fd, F_GETFL, 0);
        fcntl(_client_fd, F_SETFL, flags | O_NONBLOCK);

        return true;
    }

    bool isConnected() const {
        return _is_connected;
    }

    void disconnect() {
        if (_client_fd != -1) {
            close(_client_fd);
            _client_fd = -1;
        }
        _is_connected = false;
        std::cout << "GCSConnectionManager: Client disconnected\n";
    }

    void sendData(const std::string& data) {
        if (_client_fd != -1 && _is_connected) {
            ssize_t sent = send(_client_fd, data.c_str(), data.size(), MSG_NOSIGNAL);
            if (sent == -1) {
                if (errno == EPIPE || errno == ECONNRESET) {
                    std::cout << "GCSConnectionManager: Send failed - connection lost\n";
                    disconnect();
                }
            }
        }
    }
    
    void receiveData() {
        if (_client_fd != -1 && _is_connected) {
            std::string accumulated_data;
            char buffer[1024] = {0};
            
            // Read all available data in a loop
            while (true) {
                int valread = read(_client_fd, buffer, sizeof(buffer));
                
                if (valread > 0) {
                    if (accumulated_data.size() + valread > kMaxAccumulatedBytes) {
                        std::cerr << "GCSConnectionManager: Incoming data exceeded "
                                  << kMaxAccumulatedBytes << " bytes, dropping buffer.\n";
                        accumulated_data.clear();
                        continue;
                    }
                    accumulated_data.append(buffer, valread);
                } else if (valread == 0) {
                    // Connection closed by client
                    std::cout << "GCSConnectionManager: Client closed connection\n";
                    disconnect();
                    return;
                } else if (valread == -1) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        // No more data available right now
                        break;
                    } else {
                        // Real error occurred
                        perror("GCSConnectionManager: read error");
                        disconnect();
                        return;
                    }
                }
            }
            
            // Publish all accumulated data if any
            if (!accumulated_data.empty()) {
                std::cout << "GCSConnectionManager: Received: " << accumulated_data << "\n";
                bus.publish(GCSDataReceivedEvent{accumulated_data});
            }
        }
    }

private:
    void closeServerSocket() {
        if (_server_fd != -1) {
            close(_server_fd);
            _server_fd = -1;
        }
    }

    // Tek seferde biriktirilecek en fazla veri. Surekli veri basan bir istemci
    // aksi halde bu dongude sinirsiz bellek tuketebilir.
    static constexpr size_t kMaxAccumulatedBytes = 1 * 1024 * 1024;

    int _port = 1410;
    int _server_fd = -1;
    int _client_fd = -1;
    // Gonderim ve alim thread'leri tarafindan paylasilir.
    std::atomic<bool> _is_connected{false};
    EventBus& bus;
};