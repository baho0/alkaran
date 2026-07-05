#pragma once

#include "../mission/Waypoint.h"
#include <string>
#include <vector>
#include <mavsdk/plugins/telemetry/telemetry.h>
#include <mavsdk/mavsdk.h>

struct PositionEvent {
    double latitude;
    double longitude;
    double altitude;
};

struct TakeoffRequestEvent {
    double altitude;
};

struct DroneConnectedEvent {
    int system_id;
};

struct GCSConnectedEvent {
    int client_fd;
};

struct GCSDisconnectedEvent {
    int client_fd;
};

struct GCSDataReceivedEvent {
    std::string data;
};

struct ArmRequestEvent {};
struct DisarmRequestEvent {};
struct LandRequestEvent {};
struct RtlRequestEvent {};
struct HoldRequestEvent {};

struct MissionReceivedEvent {
    std::vector<Waypoint> waypoints;
    std::string mission_id = "default";
};

struct ChangeSpeedEvent {
    float speed_m_s;
};

struct MissionUploadRequestEvent {
    std::string mission_id;
};

struct MissionStartRequestEvent {
    std::string mission_id;
};

struct BatteryEvent {
    float remaining_percent;
    float voltage_v;
};

struct FlightModeEvent {
    std::string mode;
};

struct HealthEvent {
    bool is_gyrometer_calibration_ok;
    bool is_accelerometer_calibration_ok;
    bool is_magnetometer_calibration_ok;
    bool is_level_calibration_ok;
    bool is_local_position_ok;
    bool is_global_position_ok;
    bool is_home_position_ok;
};

struct AttitudeEvent {
    double yaw;
    double pitch;
    double roll;
};

struct GpsInfoEvent {
    int num_satellites;
};

struct RawGpsEvent {
    double velocity_m_s;
};

struct VehicleTypeEvent {
    std::string vehicle_type;
};

struct Px4StatusEvent {
    std::string severity;
    std::string text;
};

struct SetHomeRequestEvent {
    double lat;
    double lon;
    double alt;
    bool use_current = true;
};

struct GoToRequestEvent {
    double lat;
    double lon;
    double alt;
};

struct DetectionEvent {
    int   target_team_id;
    float cx, cy;
    float w,  h;
    float confidence;
    int   frame_w, frame_h;
};

struct LockCompleteEvent {
    int target_team_id;
    int cx, cy, w, h;
};

struct CompetitionStartEvent {};
struct CompetitionStopEvent {};

struct JumpToMissionItemEvent {
    std::string mission_id;
    int item_index;
    double lat = 0.0;
    double lon = 0.0;
};

// ─────────────────────────────────────────────────────────────────────────
// KAMIKAZE — Sartname §6.2
// ─────────────────────────────────────────────────────────────────────────
// Sartname §6.2: Savasan IHA gorevi (hava-hava) ile Kamikaze gorevi
// (yer-hava) ayni musabaka turunda yapilabilir, ama tek seferlik puan
// kazanilir. Bu yuzden GCS'den hangi modu calistiracagini soyleyen ayri
// komutlar gerekiyor. Hava savunma sistemi (HSS) kacinmasi her iki modda
// da calismaya devam ediyor.

enum class MissionMode {
    AIR_COMBAT = 0,   // varsayilan — Savasan IHA (rakip hava araclarina kilit)
    KAMIKAZE   = 1    // §6.2: yer hedefi (QR) dalisi
};

// GCS'den hangi modun aktif olacagini soyler. CompetitionLoop bu event'e
// gore ic mode_'unu gunceller; baslat/durdur akisini bozmaz.
struct MissionModeChangeEvent {
    MissionMode mode;
};

// Kamikaze gorevini elle (GCS butonu) tetiklemek icin. Sartname zorunlu
// kilmiyor, ama operator istedigi an dalisa girmek isteyebilir; bunu
// CompetitionLoop'a bildiririz. Eger MissionMode KAMIKAZE degilse yok
// sayilir (guvenlik).
struct KamikazeStartEvent {};
struct KamikazeAbortEvent {};

// Vision tarafindan QR okundugunda yayinlanir (gercekte D80 Jetson
// pipeline'i, simdi MockDetector). qr_metni sunucuya bu metni
// `qrMetni` alaninda gondermek icin kullanilir.
struct QRDetectedEvent {
    std::string qr_metni;
    // Sartname §6.2: QR kodu kilitlenme dortgeninin ICINDE olmali, en az
    // %5 boyutta. Bu degerler bizi kamikaze paketini ne zaman gonderecegimize
    // ikna etmek icin gerekli.
    int cx = 0, cy = 0, w = 0, h = 0;
    int frame_w = 640, frame_h = 480;
    float confidence = 0.0f;
};

// ─────────────────────────────────────────────────────────────────────────
// OFFBOARD CONTROL EVENTS — Kamikaze dik dalis kontrolu
// ─────────────────────────────────────────────────────────────────────────
// Offboard modunu baslat/birak ve dik dalis stance'ini kontrol et.
// EventController bu eventleri MAVSDK komutlarina cevirir.

struct OffboardStartEvent {};
struct OffboardStopEvent {};
struct KamikazeDiveStartedEvent {};
struct KamikazeRecoveryEvent    {};
struct DiveAttitudeEvent {
    float roll_deg;      // kanatlar duz (dive'da 0)
    float pitch_deg;     // burun asagi (dive'da ~-50°)
    float yaw_deg;       // burnu QR'a cevirmek icin
    float throttle;      // dik dalista dusuk hiz (0.25) vs pullout yuksek (0.85)
};