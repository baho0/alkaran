#pragma once

#include <ctime>
#include <string>

// Bir fotografa gomulecek konum bilgisi.
struct GeoTag {
    bool valid = false;        // gecerli bir GPS fix'i var mi
    double latitude = 0.0;     // derece, WGS-84
    double longitude = 0.0;    // derece, WGS-84
    double altitude_m = 0.0;   // deniz seviyesinden (AMSL)
    double yaw_deg = 0.0;      // gercek kuzeye gore burun yonu
    bool yaw_valid = false;
    int num_satellites = 0;
    std::time_t utc = 0;       // cekim ani (UTC)
};

// Fotografa GPS EXIF etiketlerini gomer. Basarisizlikta false doner ve
// error'a sebebi yazar; fotograf her durumda diskte kalir.
bool writeGpsExif(const std::string& path, const GeoTag& tag, std::string& error);

// Derleme sirasinda exiv2 bulundu mu (bulunmadiysa geotag atlanir).
bool exifSupportAvailable();
