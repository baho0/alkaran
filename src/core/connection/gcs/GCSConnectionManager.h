#pragma once

#include <memory>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <unistd.h>
#include <fcntl.h>
#include <iostream>
#include <atomic>
#include <cstring>
#include <cerrno>
#include <string>
#include "../../../third_party/json.hpp"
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
        resetReceiveState();

        int flags = fcntl(_client_fd, F_GETFL, 0);
        fcntl(_client_fd, F_SETFL, flags | O_NONBLOCK);

        enableKeepalive(_client_fd);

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
        resetReceiveState();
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
    
    // TCP bir bayt akisidir: bir read() cagrisi tam olarak bir mesaja denk
    // gelmez. Iki mesaj tek okumaya dusebilir ("{...}\n{...}") ya da bir mesaj
    // iki okumaya bolunebilir. Bu yuzden veri kalici bir tamponda birikir ve
    // yalnizca newline ile tamamlanmis satirlar mesaj olarak yayinlanir.
    void receiveData() {
        if (_client_fd == -1 || !_is_connected) {
            return;
        }

        char buffer[4096];

        // Read all available data in a loop
        while (true) {
            int valread = read(_client_fd, buffer, sizeof(buffer));

            if (valread > 0) {
                if (_rx_buffer.size() + static_cast<size_t>(valread) > kMaxAccumulatedBytes) {
                    std::cerr << "GCSConnectionManager: Incoming message exceeded "
                              << kMaxAccumulatedBytes
                              << " bytes, dropping and resyncing at next newline.\n";
                    _rx_buffer.clear();
                    _resyncing = true;
                }
                _rx_buffer.append(buffer, valread);
            } else if (valread == 0) {
                // Connection closed by client
                std::cout << "GCSConnectionManager: Client closed connection\n";
                disconnect();
                return;
            } else {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    // No more data available right now
                    break;
                }
                // Real error occurred
                perror("GCSConnectionManager: read error");
                disconnect();
                return;
            }
        }

        processReceiveBuffer();
    }

private:
    // Radyo/telsiz gibi linklerde bağlantı FIN/RST göndermeden sessizce
    // kopabilir; keepalive olmadan bu ancak OS'un TCP retransmisyon zaman
    // asimi (dakikalar surebilir) sonunda send() hatasiyla fark edilirdi. Bu
    // ayarla ~4 saniye (1s idle + 3 * 1s prob) sessizlik sonrasi kopuk
    // baglanti send()/read() uzerinde ETIMEDOUT/EPIPE olarak yakalanir.
    static void enableKeepalive(int fd) {
        int enable = 1;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &enable, sizeof(enable));

        int idle = 1;      // ilk probdan once beklenecek bosta kalma suresi (sn)
        int interval = 1;  // problar arasi sure (sn)
        int count = 3;     // kopuk sayilmadan once gonderilecek prob sayisi
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
    }

    void processReceiveBuffer() {
        // Asilan bir mesajin kalanini at: bir sonraki newline'a kadar ilerle.
        if (_resyncing) {
            const size_t nl = _rx_buffer.find('\n');
            if (nl == std::string::npos) {
                _rx_buffer.clear();
                return;
            }
            _rx_buffer.erase(0, nl + 1);
            _resyncing = false;
            _seen_newline = true;
        }

        size_t start = 0;
        size_t nl;
        while ((nl = _rx_buffer.find('\n', start)) != std::string::npos) {
            _seen_newline = true;
            publishMessage(_rx_buffer.substr(start, nl - start));
            start = nl + 1;
        }
        if (start > 0) {
            _rx_buffer.erase(0, start);
        }

        // Newline gondermeyen bir istemci icin emniyet: tampon tek basina
        // gecerli bir JSON belgesiyse mesaj tamamlanmis demektir. accept()
        // DOM kurmadan sadece dogrular. Bir kez newline gorduysek istemcinin
        // cerceveleme kullandigini biliriz ve bu yola hic girmeyiz.
        if (!_seen_newline && !_rx_buffer.empty() && nlohmann::json::accept(_rx_buffer)) {
            publishMessage(_rx_buffer);
            _rx_buffer.clear();
        }
    }

    void publishMessage(std::string message) {
        // CRLF gonderen istemciler icin bastaki/sondaki bosluklari kirp.
        const char* ws = " \t\r\n";
        const size_t first = message.find_first_not_of(ws);
        if (first == std::string::npos) {
            return; // bos satir
        }
        const size_t last = message.find_last_not_of(ws);
        message = message.substr(first, last - first + 1);

        std::cout << "GCSConnectionManager: Received: " << message << "\n";
        bus.publish(GCSDataReceivedEvent{message});
    }

    void resetReceiveState() {
        _rx_buffer.clear();
        _rx_buffer.shrink_to_fit();
        _resyncing = false;
        _seen_newline = false;
    }

    void closeServerSocket() {
        if (_server_fd != -1) {
            close(_server_fd);
            _server_fd = -1;
        }
    }

    // Tek bir mesaj icin biriktirilecek en fazla veri. Newline gondermeyen ya
    // da surekli veri basan bir istemci aksi halde sinirsiz bellek tuketebilir.
    static constexpr size_t kMaxAccumulatedBytes = 1 * 1024 * 1024;

    // Yarim kalan mesajin bir sonraki read()'e tasinabilmesi icin baglanti
    // boyunca yasayan tampon (resetReceiveState ile sifirlanir).
    std::string _rx_buffer;
    bool _resyncing = false;    // asan mesajin kalani atiliyor
    bool _seen_newline = false; // istemci newline cerceveleme kullaniyor mu

    int _port = 1410;
    int _server_fd = -1;
    int _client_fd = -1;
    // Gonderim ve alim thread'leri tarafindan paylasilir.
    std::atomic<bool> _is_connected{false};
    EventBus& bus;
};