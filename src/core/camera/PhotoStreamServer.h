#pragma once

#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../config/ConfigManager.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"

// Cekilen fotograflari ham JPEG olarak yer istasyonuna akitan TCP sunucusu
// (varsayilan port 14002).
//
// PROTOKOL - her cekim tek bir cerceveye sarilir:
//
//   begin\n
//   {"type":"photo","name":"alkaran_00007.jpg","size":2481920, ...}\n
//   <tam olarak "size" bayt ham JPEG>
//   end\n
//
// "begin" cekim BASLADIGI anda, JPEG dosya diske tam yazilir yazilmaz, "end"
// ise gonderim bittiginde gider. Cekim basarisiz olursa fotograf yerine
// {"type":"error",...} satiri gider ama cerceve yine "end" ile kapanir:
// istemci hicbir zaman yarim bir cerceveyle beklemede kalmaz.
//
// Basliktaki "size" alani protokolun kilit noktasi: ham JPEG baytlari icinde
// "end" dizisi de gecebilir, bu yuzden sinir metin aranarak degil bayt sayarak
// bulunur.
//
// Tum soket islemleri tek bir is parcaciginda (serverLoop) yapilir; olay
// veriyolundan gelen istekler yalnizca kuyruga birakilir. Boylece kamera is
// parcacigi bir istemcinin yavas baglantisi yuzunden asla bloklanmaz.
class PhotoStreamServer {
public:
    PhotoStreamServer(EventBus& bus, const PhotoStreamConfig& config);
    ~PhotoStreamServer();

    PhotoStreamServer(const PhotoStreamServer&) = delete;
    PhotoStreamServer& operator=(const PhotoStreamServer&) = delete;

    // Olaylara abone olur ve sunucu is parcacigini baslatir.
    void start();

    // Is parcacigini durdurur, istemcileri ve dinleme soketini kapatir.
    void stop();

    size_t clientCount() const { return _client_count.load(); }

private:
    enum class ItemKind {
        Begin, // cekim basladi
        Photo, // diskteki dosya gonderilecek
        Error, // cekim basarisiz
        End    // cerceve kapaniyor
    };

    struct Item {
        ItemKind kind = ItemKind::Begin;
        std::string path; // Photo: diskteki JPEG
        int waypoint_index = -1;
        std::string mission_id;
        double latitude = 0.0;
        double longitude = 0.0;
        double altitude = 0.0;  // goreli irtifa (kalkis noktasina gore)
        bool geotagged = false;
        std::string reason; // Error
    };

    struct Client {
        int fd = -1;
        // Cerceve ortasinda baglanan istemciye yarim veri gonderilmez; ilk
        // "begin" ile birlikte armed olur.
        bool armed = false;
        std::string peer;
    };

    // --- olay veriyolu tarafi (kamera is parcacigi) ---
    void subscribeEvents();
    void enqueue(Item item);

    // --- sunucu is parcacigi ---
    void serverLoop();
    bool openListenSocket();
    void closeListenSocket();
    void acceptClient();
    void drainQueue();
    void requeueFront(const Item& item);

    void handle(const Item& item);
    void sendBegin();
    void sendEnd();
    void sendPhoto(const Item& item);
    void sendError(const Item& item);

    // head + body tum "armed" istemcilere gonderilir; gonderemeyen istemci
    // dusurulur.
    void broadcast(const std::string& head, const std::string& body);
    static bool sendAll(int fd, const char* data, size_t size);
    void dropClient(size_t index, const std::string& reason);
    void closeClients();

    static bool readFile(const std::string& path, size_t maxBytes, std::string& out,
                         std::string& error);
    static std::string baseName(const std::string& path);

    EventBus& _bus;
    PhotoStreamConfig _config;

    std::thread _thread;
    std::atomic<bool> _running{false};
    bool _subscribed = false;

    std::mutex _queue_mutex;
    std::deque<Item> _queue;

    // Yalnizca sunucu is parcacigi tarafindan kullanilir.
    int _listen_fd = -1;
    std::vector<Client> _clients;
    bool _frame_open = false;

    // Kamera is parcacigi "istemci var mi" diye buna bakar.
    std::atomic<size_t> _client_count{0};
    std::atomic<bool> _warned_no_client{false};

    // Bir fotograf gonderim sirasinda kopan istemciyi bekliyoruz: bu true
    // iken kamera is parcacigi hicbir istemci olmasa bile kuyruga yazmaya
    // devam eder (aksi halde yeniden baglanan istemci araya giren cekimleri
    // hic goremezdi).
    std::atomic<bool> _awaiting_reconnect{false};
};
