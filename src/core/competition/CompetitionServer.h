#pragma once
#include "SimpleHttp.h"
#include "CompetitionTypes.h"
#include "../../third_party/json.hpp"
#include <vector>
#include <mutex>
#include <atomic>
#include <iostream>

using json = nlohmann::json;

class CompetitionServer {
public:
    CompetitionServer(const std::string& host, int port,
                      int team_no, const std::string& user, const std::string& pass)
        : http_(host, port), team_no_(team_no), user_(user), pass_(pass) {}

    bool login() {
        json j; j["kadi"] = user_; j["sifre"] = pass_;
        auto r = http_.post("/api/giris", j.dump());
        if (r.ok) std::cout << "[Server] Giris basarili\n";
        else      std::cerr << "[Server] Giris basarisiz: " << r.status_code << "\n";
        return r.ok;
    }

    ServerTime getServerTime() {
        ServerTime st;
        auto r = http_.get("/api/sunucusaati");
        if (!r.ok) return st;
        try {
            auto resp = json::parse(r.body);
            st.saat       = resp.value("saat", 0);
            st.dakika     = resp.value("dakika", 0);
            st.saniye     = resp.value("saniye", 0);
            st.milisaniye = resp.value("milisaniye", 0);
            std::cout << "[Server] Sunucu saati: "
                      << st.saat << ":" << st.dakika << ":" << st.saniye << "\n";
        } catch (...) {}
        return st;
    }

    std::vector<RivalUAV> sendTelemetry(const CompetitionTelemetryPacket& p) {
        json j;
        j["takim_numarasi"] = p.takim_numarasi;
        j["iha_enlem"]      = p.iha_enlem;
        j["iha_boylam"]     = p.iha_boylam;
        j["iha_irtifa"]     = p.iha_irtifa;
        j["iha_dikilme"]    = p.iha_dikilme;
        j["iha_yonelme"]    = p.iha_yonelme;
        j["iha_yatis"]      = p.iha_yatis;
        j["iha_hiz"]        = p.iha_hiz;
        j["iha_batarya"]    = p.iha_batarya;
        j["iha_otonom"]     = p.iha_otonom;
        j["iha_kilitlenme"] = p.iha_kilitlenme;
        j["hedef_merkez_X"] = p.hedef_merkez_X;
        j["hedef_merkez_Y"] = p.hedef_merkez_Y;
        j["hedef_genislik"] = p.hedef_genislik;
        j["hedef_yukseklik"]= p.hedef_yukseklik;
        j["gps_saati"]      = p.gps_saati;

        auto r = http_.post("/api/telemetri_gonder", j.dump());
        std::vector<RivalUAV> rivals;
        if (!r.ok) return rivals;

        try {
            auto resp = json::parse(r.body);
            if (resp.contains("konumBilgileri") && resp["konumBilgileri"].is_array()) {
                for (auto& rv : resp["konumBilgileri"]) {
                    RivalUAV u;
                    u.takim_numarasi = rv.value("takim_numarasi", 0);
                    if (u.takim_numarasi == team_no_) continue;
                    u.isim        = rv.value("isim", "");
                    u.iha_enlem   = rv.value("iha_enlem", 0.0);
                    u.iha_boylam  = rv.value("iha_boylam", 0.0);
                    u.iha_irtifa  = rv.value("iha_irtifa", 0.0);
                    u.iha_dikilme = rv.value("iha_dikilme", 0.0);
                    u.iha_yonelme = rv.value("iha_yonelme", 0.0);
                    u.iha_yatis   = rv.value("iha_yatis", 0.0);
                    u.iha_hiz     = rv.value("iha_hizi", rv.value("iha_hiz", 0.0));
                    u.zaman_farki = rv.value("zaman_farki", 0.0);
                    rivals.push_back(u);
                }
            }
        } catch (const std::exception& e) {
            std::cerr << "[Server] Parse hatasi: " << e.what() << "\n";
        }

        {
            std::lock_guard<std::mutex> lk(mtx_);
            cached_ = rivals;
            cache_version_++;
        }
        return rivals;
    }

    bool reportLock(int saat, int dakika, int saniye, int milisaniye, int otonom) {
        json j;
        j["kilitlenmeBitisZamani"] = {
            {"saat", saat}, {"dakika", dakika},
            {"saniye", saniye}, {"milisaniye", milisaniye}
        };
        j["otonom_kilitlenme"] = otonom;
        auto r = http_.post("/api/kilitlenme_bilgisi", j.dump());
        if (r.ok) std::cout << "[Server] Kilit bildirildi\n";
        return r.ok;
    }

    bool reportKamikaze(int bSaat, int bDak, int bSan, int bMs,
                        int eSaat, int eDak, int eSan, int eMs,
                        const std::string& qrMetni) {
        json j;
        j["kamikazeBaslangicZamani"] = {
            {"saat", bSaat}, {"dakika", bDak},
            {"saniye", bSan}, {"milisaniye", bMs}
        };
        j["kamikazeBitisZamani"] = {
            {"saat", eSaat}, {"dakika", eDak},
            {"saniye", eSan}, {"milisaniye", eMs}
        };
        j["qrMetni"] = qrMetni;
        auto r = http_.post("/api/kamikaze_bilgisi", j.dump());
        if (r.ok) std::cout << "[Server] Kamikaze bildirildi\n";
        return r.ok;
    }

    QRKoordinat getQRKoordinat() {
        QRKoordinat qr;
        auto r = http_.get("/api/qr_koordinati");
        if (!r.ok) return qr;
        try {
            auto resp = json::parse(r.body);
            qr.enlem  = resp.value("qrEnlem", 0.0);
            qr.boylam = resp.value("qrBoylam", 0.0);
            std::cout << "[Server] QR koordinat: " << qr.enlem << ", " << qr.boylam << "\n";
        } catch (...) {}
        return qr;
    }

    std::vector<HSSZone> getHSSZones() {
        std::vector<HSSZone> zones;
        auto r = http_.get("/api/hss_koordinatlari");
        if (!r.ok) return zones;
        try {
            auto resp = json::parse(r.body);
            if (resp.contains("hss_koordinat_bilgileri") && resp["hss_koordinat_bilgileri"].is_array()) {
                for (auto& h : resp["hss_koordinat_bilgileri"]) {
                    HSSZone z;
                    z.id        = h.value("id", 0);
                    z.enlem     = h.value("hssEnlem", 0.0);
                    z.boylam    = h.value("hssBoylam", 0.0);
                    z.yaricap_m = h.value("hssYaricap", 0.0);
                    zones.push_back(z);
                }
            }
            std::cout << "[Server] " << zones.size() << " HSS bolgesi alindi\n";
        } catch (...) {}

        { std::lock_guard<std::mutex> lk(mtx_hss_); hss_zones_ = zones; }
        return zones;
    }

    std::vector<HSSZone> getCachedHSS() {
        std::lock_guard<std::mutex> lk(mtx_hss_);
        return hss_zones_;
    }

    std::vector<RivalUAV> getCachedRivals() {
        std::lock_guard<std::mutex> lk(mtx_);
        return cached_;
    }

    uint64_t getCacheVersion() const {
        return cache_version_.load();
    }

    int teamNo() const { return team_no_; }

private:
    SimpleHttp http_;
    int team_no_;
    std::string user_, pass_;
    std::mutex mtx_;
    std::mutex mtx_hss_;
    std::vector<RivalUAV> cached_;
    std::vector<HSSZone>  hss_zones_;
    std::atomic<uint64_t> cache_version_{0};
};