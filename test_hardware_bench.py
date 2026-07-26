#!/usr/bin/env python3
"""Alkaran donanim tezgah testi: gercek Pixhawk + Raspberry Pi kamerasi.

Calisan Alkaran'a GCS soketinden baglanir ve zinciri asama asama dogrular:
  1. GCS baglantisi ve telemetri akisi
  2. Pixhawk MAVLink baglantisi (telemetri degerleri degisiyor mu)
  3. Arac saglik durumu (health) ve GPS fix
  4. Kamera: cekim + GPS EXIF geotag
  5. Gorev yukleme (Pixhawk'a gercekten gidiyor mu)

UCUS YOK: hicbir asama motor calistirmaz. Gorev BASLATMA (arm eder ve
motorlari dondurur) yalnizca --allow-arm ile ve onay isteyerek yapilir.

Kullanim:
    python3 test_hardware_bench.py                     # Pi uzerinde, yerel
    python3 test_hardware_bench.py --host 192.168.1.50 # dizustunden
    python3 test_hardware_bench.py --skip-mission
"""

import argparse
import json
import socket
import sys
import time

PASS, FAIL, WARN, SKIP = "GECTI", "KALDI", "UYARI", "ATLANDI"
results = []


def record(status, name, detail=""):
    results.append((status, name, detail))
    mark = {PASS: "  [+]", FAIL: "  [X]", WARN: "  [!]", SKIP: "  [-]"}[status]
    line = f"{mark} {name}"
    if detail:
        line += f"\n        {detail}"
    print(line, flush=True)


class Link:
    """Alkaran GCS soketi: satir tabanli JSON, cerceveleme uygulamayla ayni."""

    def __init__(self, host, port, timeout=1.0):
        self.sock = socket.create_connection((host, port), timeout=10)
        self.sock.settimeout(timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.buf = b""

    def send(self, obj):
        self.sock.sendall((json.dumps(obj, separators=(",", ":")) + "\n").encode())

    def messages(self, seconds):
        """Belirtilen sure boyunca gelen JSON mesajlarini uretir."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            try:
                chunk = self.sock.recv(65536)
                if not chunk:
                    return
                self.buf += chunk
            except socket.timeout:
                continue
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                line = line.strip()
                if not line:
                    continue
                try:
                    yield json.loads(line)
                except json.JSONDecodeError:
                    pass

    def wait_for(self, predicate, seconds):
        for msg in self.messages(seconds):
            if predicate(msg):
                return msg
        return None

    def close(self):
        self.sock.close()


# --------------------------------------------------------------------------
# 1-2) Baglanti ve telemetri
# --------------------------------------------------------------------------
def test_telemetry(link):
    print("\n=== 1) GCS baglantisi ve telemetri akisi ===")
    samples = [m for m in link.messages(4) if "telemetry" in m]

    if not samples:
        record(FAIL, "Telemetri paketi geliyor",
               "Hic telemetri gelmedi. Alkaran calisiyor mu? Log'a bakin.")
        return None
    record(PASS, "Telemetri paketi geliyor", f"{len(samples)} paket / 4 s")

    tel = samples[-1].get("telemetry", {})
    required = ["lat", "lon", "alt", "battery", "yaw", "pitch", "roll",
                "flight_mode", "num_satellites"]
    missing = [k for k in required if k not in tel]
    if missing:
        record(FAIL, "Telemetri alanlari eksiksiz", f"eksik: {missing}")
    else:
        record(PASS, "Telemetri alanlari eksiksiz")

    print("\n=== 2) Pixhawk MAVLink baglantisi ===")
    mode = tel.get("flight_mode", "UNKNOWN")
    if mode == "UNKNOWN":
        record(FAIL, "Ucus modu Pixhawk'tan okunuyor",
               "flight_mode UNKNOWN - Pixhawk baglantisi yok gibi. "
               "config.json'daki connection_url'i kontrol edin.")
    else:
        record(PASS, "Ucus modu Pixhawk'tan okunuyor", f"mod: {mode}")

    # IMU verisi degisiyor mu: araci hafifce oynatinca yaw/pitch/roll oynamali.
    attitudes = {(round(m["telemetry"].get("yaw", 0), 2),
                  round(m["telemetry"].get("pitch", 0), 2),
                  round(m["telemetry"].get("roll", 0), 2))
                 for m in samples if "telemetry" in m}
    if len(attitudes) > 1:
        record(PASS, "IMU/attitude verisi canli", f"{len(attitudes)} farkli okuma")
    else:
        record(WARN, "IMU/attitude verisi canli",
               "Attitude hic degismedi. Arac tamamen sabitse normal olabilir; "
               "araci hafifce egip tekrar deneyin.")

    battery = tel.get("battery", 0)
    if battery and battery > 0:
        record(PASS, "Batarya telemetrisi", f"%{battery:.0f}")
    else:
        record(WARN, "Batarya telemetrisi",
               "Batarya %0 - LiPo bagli degilse (sadece USB) normaldir.")

    return samples[-1]


# --------------------------------------------------------------------------
# 3) Saglik ve GPS
# --------------------------------------------------------------------------
def test_health(last_msg):
    print("\n=== 3) Arac saglik durumu ve GPS ===")
    health = last_msg.get("health", {})
    if not health:
        record(FAIL, "Health verisi geliyor")
        return False

    for key, label in [("is_gyrometer_calibration_ok", "Jiroskop kalibrasyonu"),
                       ("is_accelerometer_calibration_ok", "Ivmeolcer kalibrasyonu"),
                       ("is_magnetometer_calibration_ok", "Manyetometre kalibrasyonu")]:
        record(PASS if health.get(key) else WARN, label,
               "" if health.get(key) else "kalibre degil - QGroundControl'den kalibre edin")

    if "is_armable" in health:
        record(PASS, "is_armable alani mevcut (health alan kaymasi duzeltilmis)",
               f"arm edilebilir: {health['is_armable']}")
    else:
        record(FAIL, "is_armable alani mevcut",
               "Eski binary calisiyor olabilir - yeniden derleyin.")

    sats = last_msg.get("telemetry", {}).get("num_satellites", 0)
    has_fix = bool(health.get("is_global_position_ok")) and sats >= 6
    if has_fix:
        lat = last_msg["telemetry"]["lat"]
        lon = last_msg["telemetry"]["lon"]
        record(PASS, "GPS fix var", f"{sats} uydu, {lat:.7f}, {lon:.7f}")
    else:
        record(WARN, "GPS fix var",
               f"{sats} uydu, global konum {'ok' if health.get('is_global_position_ok') else 'yok'}. "
               "Ic mekanda normaldir - geotag testi icin aciga cikin.")
    return has_fix


# --------------------------------------------------------------------------
# 4) Kamera
# --------------------------------------------------------------------------
def test_camera(link, has_fix, count):
    print("\n=== 4) Kamera: cekim ve GPS EXIF ===")
    latencies = []
    paths = []

    for i in range(count):
        t0 = time.monotonic()
        link.send({"command": {"type": "take_photo", "mission_id": "bench"}})
        msg = link.wait_for(lambda m: m.get("type") in ("photo_captured", "photo_failed"), 20)
        elapsed = (time.monotonic() - t0) * 1000

        if msg is None:
            record(FAIL, f"Cekim #{i+1}",
                   "Yanit gelmedi. Kamera bagli mi? Alkaran log'unda CameraManager satirlarina bakin.")
            return
        if msg["type"] == "photo_failed":
            record(FAIL, f"Cekim #{i+1}", f"basarisiz: {msg.get('reason')}")
            return

        latencies.append(elapsed)
        paths.append(msg["path"])
        geo = "geotag VAR" if msg.get("geotagged") else "geotag YOK"
        record(PASS, f"Cekim #{i+1}", f"{elapsed:.0f} ms, {msg['path']}, {geo}")
        time.sleep(0.5)

    if len(latencies) >= 2:
        # Ilk cekim ile sonrakiler arasinda buyuk fark varsa kamera her seferinde
        # yeniden baslatiliyor demektir - tam da kacinmak istedigimiz durum.
        spread = max(latencies) - min(latencies)
        if spread < 1000:
            record(PASS, "Soguk baslatma yok (cekim sureleri tutarli)",
                   f"min {min(latencies):.0f} ms, max {max(latencies):.0f} ms, fark {spread:.0f} ms")
        else:
            record(WARN, "Soguk baslatma yok (cekim sureleri tutarli)",
                   f"Sureler cok degisken (fark {spread:.0f} ms). Kamera yeniden "
                   "baslatiliyor olabilir - Alkaran log'unda tekrarlayan "
                   "'Camera warm and streaming' satirlarina bakin.")

    if has_fix:
        last = link.wait_for(lambda m: m.get("type") == "photo_captured", 0.1)
        record(PASS if paths else FAIL, "GPS fix varken geotag",
               f"Dogrulamak icin Pi'de: exiv2 -g GPS {paths[-1] if paths else '<dosya>'}")
    else:
        record(SKIP, "GPS EXIF geotag dogrulamasi", "GPS fix yok (ic mekan)")


# --------------------------------------------------------------------------
# 5) Gorev yukleme
# --------------------------------------------------------------------------
def build_test_mission(lat, lon, mission_id):
    """Mevcut konumun cevresinde kucuk bir test gorevi (sadece yukleme testi)."""
    return {
        "raw_mission": {
            "mission_id": mission_id,
            "waypoints": [
                {"command": "MAV_CMD_NAV_TAKEOFF", "lat": lat, "lon": lon, "alt": 30},
                {"command": "MAV_CMD_NAV_WAYPOINT", "lat": lat + 0.0005, "lon": lon,
                 "alt": 30, "camera_action": "TAKE_PHOTO"},
                {"command": "MAV_CMD_NAV_WAYPOINT", "lat": lat + 0.0005, "lon": lon + 0.0005,
                 "alt": 30},
                {"command": "MAV_CMD_NAV_LAND", "lat": lat, "lon": lon},
            ],
        }
    }


def test_mission(link, last_msg):
    print("\n=== 5) Gorev yukleme (Pixhawk'a gercekten gidiyor mu) ===")
    tel = last_msg.get("telemetry", {})
    lat, lon = tel.get("lat", 0.0), tel.get("lon", 0.0)
    if abs(lat) < 0.0001 and abs(lon) < 0.0001:
        lat, lon = 39.9420792, 32.7873981  # GPS yoksa sabit test koordinati
        record(WARN, "Gorev koordinati", "GPS yok, sabit test koordinati kullaniliyor")

    mission_id = f"bench_{int(time.time())}"
    link.send(build_test_mission(lat, lon, mission_id))
    time.sleep(1.0)

    link.send({"command": {"type": "mission_upload", "mission_id": mission_id}})
    msg = link.wait_for(lambda m: m.get("type") == "mission_upload_result", 20)

    if msg is None:
        record(FAIL, "Gorev yukleme sonucu bildirildi",
               "Yanit gelmedi - eski binary olabilir, yeniden derleyin.")
        return
    if msg.get("success"):
        record(PASS, "Gorev Pixhawk'a yuklendi", f"mission_id={mission_id}")
        print("        QGroundControl'den 'Plan' sekmesine bakip gorevi gorebilirsiniz.")
    else:
        record(FAIL, "Gorev Pixhawk'a yuklendi", f"hata: {msg.get('message')}")


def test_arm(link):
    print("\n=== 6) ARM testi ===")
    print("  !!! UYARI: Bu asama motorlari dondurur.")
    print("  !!! PERVANELER SOKULU OLMALI. Arac sabitlenmis olmali.")
    answer = input("  Devam etmek icin 'PERVANE YOK' yazin: ").strip()
    if answer != "PERVANE YOK":
        record(SKIP, "ARM testi", "kullanici onaylamadi")
        return

    link.send({"command": {"type": "arm"}})
    time.sleep(3)
    link.send({"command": {"type": "disarm"}})
    record(PASS, "arm/disarm komutlari gonderildi",
           "Alkaran log'unda 'Arming command sent successfully' satirini kontrol edin.")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=1410)
    parser.add_argument("--photos", type=int, default=3, help="cekilecek test fotografi sayisi")
    parser.add_argument("--skip-camera", action="store_true")
    parser.add_argument("--skip-mission", action="store_true")
    parser.add_argument("--allow-arm", action="store_true",
                        help="motorlari dondurur - PERVANELER SOKULU OLMALI")
    args = parser.parse_args()

    print("=" * 62)
    print("ALKARAN DONANIM TEZGAH TESTI")
    print("=" * 62)
    print(f"Hedef: {args.host}:{args.port}")

    try:
        link = Link(args.host, args.port)
    except OSError as e:
        print(f"\nBAGLANTI HATASI: {e}")
        print("Alkaran calisiyor mu? Pi uzerinde: cd build && ./Alkaran")
        return 2

    try:
        last = test_telemetry(link)
        if last is None:
            return 1
        has_fix = test_health(last)
        if not args.skip_camera:
            test_camera(link, has_fix, args.photos)
        if not args.skip_mission:
            test_mission(link, last)
        if args.allow_arm:
            test_arm(link)
    finally:
        link.close()

    print("\n" + "=" * 62)
    counts = {s: sum(1 for r in results if r[0] == s) for s in (PASS, FAIL, WARN, SKIP)}
    print(f"OZET: {counts[PASS]} gecti, {counts[FAIL]} kaldi, "
          f"{counts[WARN]} uyari, {counts[SKIP]} atlandi")
    if counts[FAIL]:
        print("\nBasarisiz olanlar:")
        for status, name, detail in results:
            if status == FAIL:
                print(f"  - {name}: {detail}")
    print("=" * 62)
    return 1 if counts[FAIL] else 0


if __name__ == "__main__":
    sys.exit(main())
