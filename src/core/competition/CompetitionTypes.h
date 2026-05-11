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

// HSS bölgesinden kaçış waypoint hesabı — TANJANT ÇIKIŞI
// Eski yöntem: bölge merkezinden uçağa doğru çizgiyi uzatıp dışarıda nokta üret.
// Sorun: uçağın yönelimi hesaba katılmıyor → 180° dönüş gerekebilir → sabit
//        kanat uçak dönüş arkı bittiğinde bölge içine tekrar düşüyor → spiral.
// Yeni yöntem: merkez→uçak vektörünü 90° döndürerek iki TANJANT çıkış noktası
//              üret (sol ve sağ). Uçağın mevcut yönelimine yakın olan tarafı
//              seç → uçak az dönüşle bölgeye paralel uçar, sonra çıkar.
// EXTRA_BUFFER: GPS gürültüsü + dönüş yarıçapı için ek tampon.
inline bool calcEvadePoint(double my_lat, double my_lon,
                           double my_heading_deg,
                           const HSSZone& zone,
                           double safe_margin_m,
                           double& out_lat, double& out_lon) {
    double dist = haversine(my_lat, my_lon, zone.enlem, zone.boylam);
    double safe_radius = zone.yaricap_m + safe_margin_m;
    if (dist >= safe_radius) return false; // zaten güvende

    // Dönüş yarıçapı (tipik sabit kanat için ~40m) + margin için ek tampon
    constexpr double EXTRA_BUFFER_M = 40.0;
    double target_radius = safe_radius + EXTRA_BUFFER_M;

    // Merkez→uçak yönü (radial)
    double brg_radial = bearing(zone.enlem, zone.boylam, my_lat, my_lon);

    // İki tanjant yönü: radial'in 90° solu ve sağı
    double brg_left  = std::fmod(brg_radial - 90.0 + 360.0, 360.0);
    double brg_right = std::fmod(brg_radial + 90.0 + 360.0, 360.0);

    // Hangi tanjant uçağın mevcut yönelimine daha yakın?
    // headingDiff zaten 0..180 aralığında en kısa açı döndürüyor.
    double diff_left  = headingDiff(my_heading_deg, brg_left);
    double diff_right = headingDiff(my_heading_deg, brg_right);
    double brg_chosen = (diff_left <= diff_right) ? brg_left : brg_right;

    // Tanjant noktasını hesapla: merkez başlangıç noktası, target_radius
    // mesafesinde, brg_chosen yönünde. Tanjant noktası HSS sınırını teğet
    // geçtiği için uçak az dönüşle bu noktaya yönelip dışarı çıkabilir.
    double R    = 6371000.0;
    double d    = target_radius / R;
    double lat1 = degToRad(zone.enlem);
    double lon1 = degToRad(zone.boylam);
    double b    = degToRad(brg_chosen);

    double lat2 = std::asin(std::sin(lat1) * std::cos(d) +
                            std::cos(lat1) * std::sin(d) * std::cos(b));
    double lon2 = lon1 + std::atan2(std::sin(b) * std::sin(d) * std::cos(lat1),
                                     std::cos(d) - std::sin(lat1) * std::sin(lat2));
    out_lat = radToDeg(lat2);
    out_lon = radToDeg(lon2);
    return true;
}

} // namespace GeoUtils