#include "PhotoStreamServer.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "../../third_party/json.hpp"

namespace {

constexpr const char* kBeginMarker = "begin\n";
constexpr const char* kEndMarker = "end\n";

// Soket olayi beklenmezse dongu bu araliklarla uyanir; kuyruk da burada
// bosaltildigi icin "begin" isaretinin en fazla bu kadar gecikmesi mumkun.
constexpr int kPollIntervalMs = 20;

// Bir istemci veri okumayi birakirsa kuyruk sinirsiz buyumemeli. Ogeler
// yalnizca dosya YOLUNU tasir (JPEG icerigi degil), bu yuzden sinir cok
// sayida cerceve icin bile ucuzdur.
constexpr size_t kMaxQueuedItems = 256;

// Belleğe alinacak en buyuk JPEG. 11.9MP q93 ~5MB; 64MB fazlasiyla yeterli ve
// bozuk/devasa bir dosyanin Pi'nin belleğini yemesini engeller.
constexpr size_t kMaxPhotoBytes = 64ull * 1024 * 1024;

} // namespace

PhotoStreamServer::PhotoStreamServer(EventBus& bus, const PhotoStreamConfig& config)
    : _bus(bus), _config(config) {}

PhotoStreamServer::~PhotoStreamServer() {
    stop();
}

void PhotoStreamServer::start() {
    if (!_config.enabled) {
        std::cout << "PhotoStreamServer: Disabled in config, photos will not be streamed.\n";
        return;
    }
    if (_running) {
        return;
    }

    // Abonelik yalnizca bir kez: stop()/start() ikilisi ayni dinleyiciyi iki
    // kez eklemesin (EventBus'ta abonelik iptali yok).
    if (!_subscribed) {
        subscribeEvents();
        _subscribed = true;
    }

    _running = true;
    _thread = std::thread([this]() { serverLoop(); });
}

void PhotoStreamServer::stop() {
    if (!_running.exchange(false)) {
        return;
    }
    if (_thread.joinable()) {
        _thread.join();
    }
    closeClients();
    closeListenSocket();
    {
        std::lock_guard<std::mutex> lock(_queue_mutex);
        _queue.clear();
    }
}

// --- olay veriyolu tarafi -----------------------------------------------
// Bu dinleyiciler kamera is parcaciginda calisir; asla soket islemi yapmaz,
// sadece kuyruga birakir.

void PhotoStreamServer::subscribeEvents() {
    _bus.subscribe<PhotoCaptureStartedEvent>([this](const PhotoCaptureStartedEvent& event) {
        Item item;
        item.kind = ItemKind::Begin;
        item.waypoint_index = event.waypoint_index;
        item.mission_id = event.mission_id;
        enqueue(std::move(item));
    });

    _bus.subscribe<PhotoCapturedEvent>([this](const PhotoCapturedEvent& event) {
        Item photo;
        photo.kind = ItemKind::Photo;
        photo.path = event.path;
        photo.waypoint_index = event.waypoint_index;
        photo.mission_id = event.mission_id;
        photo.latitude = event.latitude;
        photo.longitude = event.longitude;
        photo.altitude = event.altitude;
        photo.geotagged = event.geotagged;
        enqueue(std::move(photo));

        Item end;
        end.kind = ItemKind::End;
        enqueue(std::move(end));
    });

    // Cekim basarisiz olsa bile cerceve kapatilmali; aksi halde istemci
    // "begin"den sonra sonsuza dek fotograf bekler.
    _bus.subscribe<PhotoCaptureFailedEvent>([this](const PhotoCaptureFailedEvent& event) {
        Item error;
        error.kind = ItemKind::Error;
        error.waypoint_index = event.waypoint_index;
        error.mission_id = event.mission_id;
        error.reason = event.reason;
        enqueue(std::move(error));

        Item end;
        end.kind = ItemKind::End;
        enqueue(std::move(end));
    });
}

void PhotoStreamServer::enqueue(Item item) {
    if (!_running) {
        return;
    }

    // Hic istemci yoksa VE bir gonderimin ortasinda kopmus bir istemciyi
    // beklemiyorsak akisa gerek yok: fotograf zaten diskte duruyor. Ama bir
    // istemci gonderim sirasinda koptuysa (_awaiting_reconnect), araya giren
    // cekimler de kuyruga yazilmaya devam etmeli; yoksa yeniden baglanan
    // istemci bu cekimleri hic goremez.
    if (_client_count.load() == 0 && !_awaiting_reconnect.load()) {
        if (item.kind == ItemKind::Photo && !_warned_no_client.exchange(true)) {
            std::cout << "PhotoStreamServer: No client connected on port " << _config.port
                      << "; photos stay on disk and are not streamed.\n";
        }
        return;
    }

    std::lock_guard<std::mutex> lock(_queue_mutex);
    if (_queue.size() >= kMaxQueuedItems) {
        std::cerr << "PhotoStreamServer: Send queue full (" << kMaxQueuedItems
                  << " items), dropping oldest.\n";
        _queue.pop_front();
    }
    _queue.push_back(std::move(item));
}

// --- sunucu is parcacigi -------------------------------------------------

bool PhotoStreamServer::openListenSocket() {
    _listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (_listen_fd == -1) {
        std::cerr << "PhotoStreamServer: socket failed: " << std::strerror(errno) << "\n";
        return false;
    }

    int opt = 1;
    ::setsockopt(_listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(static_cast<uint16_t>(_config.port));

    // bind/listen hatasinda soket kapatilmali: aksi halde dinlemeyen bir fd
    // uzerinde sonsuza dek accept denenir ve port bosalsa bile toparlanmaz.
    if (::bind(_listen_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        std::cerr << "PhotoStreamServer: bind to port " << _config.port
                  << " failed: " << std::strerror(errno) << "\n";
        closeListenSocket();
        return false;
    }
    if (::listen(_listen_fd, 4) < 0) {
        std::cerr << "PhotoStreamServer: listen failed: " << std::strerror(errno) << "\n";
        closeListenSocket();
        return false;
    }

    // Dinleme soketi bloklamayan olmali: poll POLLIN dese bile istemci arada
    // baglantiyi iptal etmisse blokeleyen bir accept() gonderim dongusunu
    // sonsuza dek dondurur.
    const int flags = ::fcntl(_listen_fd, F_GETFL, 0);
    if (flags != -1) {
        ::fcntl(_listen_fd, F_SETFL, flags | O_NONBLOCK);
    }

    std::cout << "PhotoStreamServer: Listening for photo clients on port " << _config.port
              << ".\n";
    return true;
}

void PhotoStreamServer::closeListenSocket() {
    if (_listen_fd != -1) {
        ::close(_listen_fd);
        _listen_fd = -1;
    }
}

void PhotoStreamServer::serverLoop() {
    while (_running) {
        if (_listen_fd == -1 && !openListenSocket()) {
            // Port baskasi tarafindan tutuluyor olabilir; kisa bir bekleyip
            // yeniden dene.
            for (int i = 0; i < 20 && _running; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            continue;
        }

        std::vector<pollfd> fds;
        fds.reserve(_clients.size() + 1);
        fds.push_back(pollfd{_listen_fd, POLLIN, 0});
        for (const auto& client : _clients) {
            fds.push_back(pollfd{client.fd, POLLIN, 0});
        }

        const int ready = ::poll(fds.data(), fds.size(), kPollIntervalMs);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "PhotoStreamServer: poll failed: " << std::strerror(errno)
                      << ", restarting listener.\n";
            closeClients();
            closeListenSocket();
            continue;
        }

        if (ready > 0) {
            // Sondan basa: dropClient() erase ettiginde daha kucuk indeksler
            // ve fds eslemesi bozulmaz.
            for (size_t i = _clients.size(); i-- > 0;) {
                const short revents = fds[i + 1].revents;
                if (revents == 0) {
                    continue;
                }
                if (revents & (POLLHUP | POLLERR | POLLNVAL)) {
                    dropClient(i, "connection closed");
                    continue;
                }
                // Bu tek yonlu bir akis: gelen veri yok sayilir, sadece
                // kapanmayi (recv == 0) tespit etmek icin okunur.
                char scratch[256];
                const ssize_t n = ::recv(_clients[i].fd, scratch, sizeof(scratch), MSG_DONTWAIT);
                if (n == 0) {
                    dropClient(i, "client closed connection");
                } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    dropClient(i, std::strerror(errno));
                }
            }

            if (fds[0].revents & (POLLERR | POLLNVAL)) {
                std::cerr << "PhotoStreamServer: Listen socket failed, reopening.\n";
                closeListenSocket();
                continue;
            }
            if (fds[0].revents & POLLIN) {
                acceptClient();
            }
        }

        drainQueue();
    }
}

void PhotoStreamServer::acceptClient() {
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    const int fd = ::accept(_listen_fd, reinterpret_cast<sockaddr*>(&addr), &len);
    if (fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            std::cerr << "PhotoStreamServer: accept failed: " << std::strerror(errno) << "\n";
        }
        return;
    }

    if (_clients.size() >= static_cast<size_t>(std::max(1, _config.max_clients))) {
        std::cerr << "PhotoStreamServer: Client limit (" << _config.max_clients
                  << ") reached, refusing new connection.\n";
        ::close(fd);
        return;
    }

    // Yazma zaman asimi olmadan cevap vermeyen bir istemci gonderim
    // parcacigini sonsuza dek kilitler; sinirli bekleyip baglantiyi duseriz.
    const int timeout_ms = std::max(1000, _config.send_timeout_ms);
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    // "begin"/"end" isaretleri kucuk oldugu icin Nagle onlari bekletmemeli.
    int nodelay = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

    char ip[INET_ADDRSTRLEN] = {0};
    ::inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));

    Client client;
    client.fd = fd;
    client.peer = std::string(ip) + ":" + std::to_string(ntohs(addr.sin_port));
    // Cerceve ortasinda baglandiysa bu cercevenin kalanini almaz: yarim bir
    // JPEG, hic gonderilmemis olmasindan daha kotudur.
    client.armed = !_frame_open;

    _clients.push_back(std::move(client));
    _client_count.store(_clients.size());
    _warned_no_client.store(false);
    // Bir istemci baglaninca artik kuyruk bosaltilabilir; yarim kalmis bir
    // gonderim varsa kaldigi yerden (kuyrugun basindaki oge) devam edecek.
    _awaiting_reconnect.store(false);

    std::cout << "PhotoStreamServer: Client connected from " << _clients.back().peer << " ("
              << _clients.size() << " total)"
              << (_frame_open ? ", waiting for the next capture to start streaming" : "") << ".\n";
}

void PhotoStreamServer::drainQueue() {
    while (_running) {
        // Istemci yokken kuyruk bosaltilmaz: serverLoop poll ile baglanti
        // kabul etmeye devam ettigi icin bu bloklamadan, asenkron bir
        // bekleyis olur. Istemci baglanir baglanmaz kaldigi yerden devam eder.
        if (_clients.empty()) {
            return;
        }
        Item item;
        {
            std::lock_guard<std::mutex> lock(_queue_mutex);
            if (_queue.empty()) {
                return;
            }
            item = std::move(_queue.front());
            _queue.pop_front();
        }
        handle(item);
    }
}

void PhotoStreamServer::requeueFront(const Item& item) {
    std::lock_guard<std::mutex> lock(_queue_mutex);
    _queue.push_front(item);
}

void PhotoStreamServer::handle(const Item& item) {
    switch (item.kind) {
    case ItemKind::Begin:
        sendBegin();
        break;
    case ItemKind::Photo:
        sendPhoto(item);
        break;
    case ItemKind::Error:
        sendError(item);
        break;
    case ItemKind::End:
        sendEnd();
        break;
    }
}

void PhotoStreamServer::sendBegin() {
    if (_frame_open) {
        // Onceki cerceve kapanmamis (ornegin kuyruktan oge dustu): once onu
        // kapat ki istemcinin durum makinesi bozulmasin.
        sendEnd();
    }
    // Bu cerceveyi bastan izleyebilecek herkes artik veri almaya hazir.
    for (auto& client : _clients) {
        client.armed = true;
    }
    _frame_open = true;
    broadcast(kBeginMarker, {});
}

void PhotoStreamServer::sendEnd() {
    if (!_frame_open) {
        return;
    }
    broadcast(kEndMarker, {});
    _frame_open = false;
}

void PhotoStreamServer::sendPhoto(const Item& item) {
    if (!_frame_open) {
        sendBegin(); // "begin" kaybolduysa bile cerceve dogru kapansin
    }
    if (_clients.empty()) {
        // Istemci sendBegin() sirasinda koptu: fotografi kuyrugun basina
        // geri koy, yeniden baglanan istemci bastan (temiz begin ile) alsin.
        _awaiting_reconnect = true;
        requeueFront(item);
        return;
    }

    std::string bytes;
    std::string error;
    if (!readFile(item.path, kMaxPhotoBytes, bytes, error)) {
        std::cerr << "PhotoStreamServer: Could not read " << item.path << ": " << error << "\n";
        Item failure = item;
        failure.reason = "photo could not be read: " + error;
        sendError(failure);
        return;
    }

    // Baslik gonderim aninda uretilir: "size" ile hemen ardindan gelen bayt
    // sayisi birebir ayni olmak zorunda.
    nlohmann::json header;
    header["type"] = "photo";
    header["name"] = baseName(item.path);
    header["size"] = bytes.size();
    header["waypoint_index"] = item.waypoint_index;
    header["mission_id"] = item.mission_id;
    header["lat"] = item.latitude;
    header["lon"] = item.longitude;
    header["alt"] = item.altitude;
    header["geotagged"] = item.geotagged;

    std::cout << "PhotoStreamServer: Streaming " << baseName(item.path) << " (" << bytes.size()
              << " bytes) to " << _clients.size() << " client(s).\n";

    broadcast(header.dump() + "\n", bytes);

    if (_clients.empty()) {
        // Son istemci tam gonderim sirasinda koptu: cerceve yarim kaldi.
        // Yeniden baglanacak istemci onceki yari veriyi degil, bu fotografin
        // tamamini bastan (yeni bir begin ile) alsin diye kuyruga geri koy.
        _frame_open = false;
        _awaiting_reconnect = true;
        requeueFront(item);
    }
}

void PhotoStreamServer::sendError(const Item& item) {
    if (!_frame_open) {
        sendBegin();
    }
    nlohmann::json header;
    header["type"] = "error";
    header["waypoint_index"] = item.waypoint_index;
    header["mission_id"] = item.mission_id;
    header["reason"] = item.reason;
    broadcast(header.dump() + "\n", {});
}

void PhotoStreamServer::broadcast(const std::string& head, const std::string& body) {
    for (size_t i = 0; i < _clients.size();) {
        if (!_clients[i].armed) {
            ++i;
            continue;
        }
        const int fd = _clients[i].fd;
        if (!sendAll(fd, head.data(), head.size()) ||
            (!body.empty() && !sendAll(fd, body.data(), body.size()))) {
            dropClient(i, std::string("send failed: ") + std::strerror(errno));
            continue; // erase sonrasi ayni indekste bir sonraki istemci var
        }
        ++i;
    }
}

// Kismi yazimlar TCP'de normaldir: birkac MB'lik bir JPEG tek send() ile
// gitmez, gonderilen bayt sayisi kadar ilerlenir.
bool PhotoStreamServer::sendAll(int fd, const char* data, size_t size) {
    size_t sent = 0;
    while (sent < size) {
        const ssize_t n = ::send(fd, data + sent, size - sent, MSG_NOSIGNAL);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return false; // EAGAIN dahil: SO_SNDTIMEO doldu, istemci veri cekmiyor
    }
    return true;
}

void PhotoStreamServer::dropClient(size_t index, const std::string& reason) {
    if (index >= _clients.size()) {
        return;
    }
    std::cout << "PhotoStreamServer: Client " << _clients[index].peer << " dropped (" << reason
              << ").\n";
    ::close(_clients[index].fd);
    _clients.erase(_clients.begin() + static_cast<long>(index));
    _client_count.store(_clients.size());
}

void PhotoStreamServer::closeClients() {
    for (auto& client : _clients) {
        if (client.fd != -1) {
            ::close(client.fd);
        }
    }
    _clients.clear();
    _client_count.store(0);
    _frame_open = false;
}

bool PhotoStreamServer::readFile(const std::string& path, size_t maxBytes, std::string& out,
                                 std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "file could not be opened";
        return false;
    }
    const std::streamoff size = file.tellg();
    if (size < 0) {
        error = "file size could not be determined";
        return false;
    }
    if (static_cast<size_t>(size) > maxBytes) {
        error = "file larger than " + std::to_string(maxBytes) + " bytes";
        return false;
    }

    out.resize(static_cast<size_t>(size));
    file.seekg(0);
    if (size > 0 && !file.read(&out[0], size)) {
        error = "file could not be read";
        return false;
    }
    return true;
}

std::string PhotoStreamServer::baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
