#include "GeoTag.h"

#include <cmath>
#include <iomanip>
#include <sstream>

#ifdef ALKARAN_HAVE_EXIV2
#include <exiv2/exiv2.hpp>
#endif

namespace {

// EXIF GPS koordinatlari derece/dakika/saniye rasyonel uclusu olarak saklanir.
// Saniyeyi 1/10000 hassasiyetle yaziyoruz (~3 mm) - double'in tasidigi
// hassasiyeti korumak icin fazlasiyla yeterli.
std::string toRationalDMS(double degrees) {
    degrees = std::fabs(degrees);

    auto d = static_cast<long>(degrees);
    double remainder = (degrees - static_cast<double>(d)) * 60.0;
    auto m = static_cast<long>(remainder);
    double seconds = (remainder - static_cast<double>(m)) * 60.0;

    auto s_scaled = static_cast<long>(std::llround(seconds * 10000.0));
    // Yuvarlama 60 saniyeye tasarsa dakika/dereceye devret.
    if (s_scaled >= 60 * 10000) {
        s_scaled -= 60 * 10000;
        m += 1;
    }
    if (m >= 60) {
        m -= 60;
        d += 1;
    }

    std::ostringstream out;
    out << d << "/1 " << m << "/1 " << s_scaled << "/10000";
    return out.str();
}

std::string toRational(double value, long denominator) {
    std::ostringstream out;
    out << static_cast<long>(std::llround(value * static_cast<double>(denominator)))
        << "/" << denominator;
    return out.str();
}

} // namespace

bool exifSupportAvailable() {
#ifdef ALKARAN_HAVE_EXIV2
    return true;
#else
    return false;
#endif
}

#ifdef ALKARAN_HAVE_EXIV2

bool writeGpsExif(const std::string& path, const GeoTag& tag, std::string& error) {
    if (!tag.valid) {
        error = "no valid GPS fix at capture time";
        return false;
    }

    try {
        auto image = Exiv2::ImageFactory::open(path);
        if (!image) {
            error = "could not open image";
            return false;
        }
        image->readMetadata();

        Exiv2::ExifData& exif = image->exifData();

        exif["Exif.GPSInfo.GPSVersionID"] = "2 3 0 0";
        exif["Exif.GPSInfo.GPSMapDatum"] = "WGS-84";

        exif["Exif.GPSInfo.GPSLatitudeRef"] = (tag.latitude < 0.0) ? "S" : "N";
        exif["Exif.GPSInfo.GPSLatitude"] = toRationalDMS(tag.latitude);
        exif["Exif.GPSInfo.GPSLongitudeRef"] = (tag.longitude < 0.0) ? "W" : "E";
        exif["Exif.GPSInfo.GPSLongitude"] = toRationalDMS(tag.longitude);

        // Yazilan deger kalkis noktasina gore goreli irtifadir (AMSL degil).
        // AltitudeRef: 0 = referansin ustu, 1 = altinda (deger daima pozitif).
        exif["Exif.GPSInfo.GPSAltitudeRef"] = (tag.relative_altitude_m < 0.0) ? "1" : "0";
        exif["Exif.GPSInfo.GPSAltitude"] = toRational(std::fabs(tag.relative_altitude_m), 1000);

        if (tag.yaw_valid) {
            double heading = std::fmod(tag.yaw_deg, 360.0);
            if (heading < 0.0) {
                heading += 360.0;
            }
            exif["Exif.GPSInfo.GPSImgDirectionRef"] = "T"; // gercek kuzey
            exif["Exif.GPSInfo.GPSImgDirection"] = toRational(heading, 100);
        }

        if (tag.num_satellites > 0) {
            exif["Exif.GPSInfo.GPSSatellites"] = std::to_string(tag.num_satellites);
        }
        exif["Exif.GPSInfo.GPSStatus"] = "A"; // A = olcum gecerli

        if (tag.utc != 0) {
            std::tm utc_tm{};
            if (gmtime_r(&tag.utc, &utc_tm) != nullptr) {
                std::ostringstream date;
                date << std::setfill('0')
                     << std::setw(4) << (utc_tm.tm_year + 1900) << ':'
                     << std::setw(2) << (utc_tm.tm_mon + 1) << ':'
                     << std::setw(2) << utc_tm.tm_mday;
                exif["Exif.GPSInfo.GPSDateStamp"] = date.str();

                std::ostringstream time;
                time << utc_tm.tm_hour << "/1 " << utc_tm.tm_min << "/1 " << utc_tm.tm_sec << "/1";
                exif["Exif.GPSInfo.GPSTimeStamp"] = time.str();
            }
        }

        image->writeMetadata();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    } catch (...) {
        error = "unknown exiv2 error";
        return false;
    }
}

#else // ALKARAN_HAVE_EXIV2

bool writeGpsExif(const std::string& path, const GeoTag& tag, std::string& error) {
    (void)path;
    (void)tag;
    error = "built without exiv2 (install libexiv2-dev and rebuild to enable geotagging)";
    return false;
}

#endif // ALKARAN_HAVE_EXIV2
