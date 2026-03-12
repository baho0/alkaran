#pragma once
#include <string>
#include <vector>
#include <cmath>
#include "../../third_party/json.hpp"

struct RivalUAV {
    int    takim_numarasi = 0;
    std::string isim;           
    double iha_enlem      = 0.0;
    double iha_boylam     = 0.0;
    double iha_irtifa     = 0.0;
    double iha_dikilme    = 0.0;  
    double iha_yonelme    = 0.0;   
    double iha_yatis      = 0.0;  
    double iha_hiz        = 0.0;
    double zaman_farki    = 0.0;   
};

struct ScoredTarget {
    RivalUAV rival;
    double   distance_m       = 0.0;
    double   heading_diff_deg = 0.0;
    double   closing_speed    = 0.0;
    double   altitude_diff_m  = 0.0;
    double   score            = 0.0;
};

// Sunucuya gönderilecek telemetri şartname s.7deko
struct CompetitionTelemetryPacket {
    int    takim_numarasi  = 0;
    double iha_enlem       = 0.0;
    double iha_boylam      = 0.0;
    double iha_irtifa      = 0.0;
    double iha_dikilme     = 0.0;
    double iha_yonelme     = 0.0;
    double iha_yatis       = 0.0;
    double iha_hiz         = 0.0;
    double iha_batarya     = 0.0;
    int    iha_otonom      = 1;
    int    iha_kilitlenme  = 0;
    int    hedef_merkez_X  = 0;
    int    hedef_merkez_Y  = 0;
    int    hedef_genislik  = 0;
    int    hedef_yukseklik = 0;
    nlohmann::json gps_saati;
};

// HSS bölgesi şartname s.11 dekine gmre
struct HSSZone {
    int    id        = 0;
    double enlem     = 0.0;
    double boylam    = 0.0;
    double yaricap_m = 0.0;
};

// QR koordinatı şartname s.10 daki
struct QRKoordinat {
    double enlem  = 0.0;
    double boylam = 0.0;
};

struct ServerTime {
    int saat     = 0;
    int dakika   = 0;
    int saniye   = 0;
    int milisaniye = 0;
};

namespace GeoUtils {

inline double degToRad(double d) { return d * M_PI / 180.0; }
inline double radToDeg(double r) { return r * 180.0 / M_PI; }

inline double haversine(double lat1, double lon1, double lat2, double lon2) {
    constexpr double R = 6371000.0;
    double dLat = degToRad(lat2 - lat1);
    double dLon = degToRad(lon2 - lon1);
    double a = std::sin(dLat/2)*std::sin(dLat/2) +
               std::cos(degToRad(lat1))*std::cos(degToRad(lat2))*
               std::sin(dLon/2)*std::sin(dLon/2);
    return R * 2.0 * std::atan2(std::sqrt(a), std::sqrt(1-a));
}

inline double bearing(double lat1, double lon1, double lat2, double lon2) {
    double dLon = degToRad(lon2 - lon1);
    double y = std::sin(dLon) * std::cos(degToRad(lat2));
    double x = std::cos(degToRad(lat1))*std::sin(degToRad(lat2)) -
               std::sin(degToRad(lat1))*std::cos(degToRad(lat2))*std::cos(dLon);
    return std::fmod(radToDeg(std::atan2(y, x)) + 360.0, 360.0);
}

inline double headingDiff(double h1, double h2) {
    double d = std::fmod(std::abs(h1 - h2), 360.0);
    return d > 180.0 ? 360.0 - d : d;
}

inline bool isInsideHSS(double lat, double lon, const HSSZone& z) {
    return haversine(lat, lon, z.enlem, z.boylam) <= z.yaricap_m;
}

inline bool pathCrossesHSS(double lat1, double lon1, double lat2, double lon2,
                           const std::vector<HSSZone>& zones) {
    for (auto& z : zones) {
        double midLat = (lat1 + lat2) / 2.0;
        double midLon = (lon1 + lon2) / 2.0;
        if (isInsideHSS(lat1, lon1, z) || isInsideHSS(lat2, lon2, z) ||
            isInsideHSS(midLat, midLon, z))
            return true;
    }
    return false;
}

} 