#!/usr/bin/env python3
"""
GCS Test Client - Fixed Wing RAW Mission Test
Raw mission komutları kullanarak fixed-wing uçuş testi yapar.
1410 portuna bağlanır ve raw mission gönderir.
"""

import socket
import json
import time
import sys

class GCSTestClient:
    def __init__(self, host='localhost', port=1410):
        self.host = host
        self.port = port
        self.socket = None
        
    def connect(self):
        """GCS sunucusuna bağlan"""
        try:
            self.socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.socket.connect((self.host, self.port))
            # Buffer boyutlarını artır
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 65536)
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 65536)
            # Nodelay aç (Nagle algoritmasını kapat)
            self.socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            print(f"✓ Bağlantı başarılı: {self.host}:{self.port}")
            return True
        except Exception as e:
            print(f"✗ Bağlantı hatası: {e}")
            return False
    
    def send_json(self, data):
        """JSON mesajını newline ile gönder"""
        try:
            # Compact JSON (boşluksuz)
            json_str = json.dumps(data, separators=(',', ':'))
            # Her mesaj newline ile bitsin (C++ tarafında parse için)
            message = json_str + "\n"
            
            # Mesajı tamamen gönder
            self.socket.sendall(message.encode('utf-8'))
            
            print(f"✓ Gönderildi: {len(message)} byte")
            time.sleep(0.2)  # Sunucunun işlemesi için
            return True
        except Exception as e:
            print(f"✗ Gönderme hatası: {e}")
            return False
    
    def send_raw_mission(self, mission_id="fw_raw_mission"):
        """Fixed-wing için RAW mission - MAVLink komutları ile"""
        mission_data = {
            "raw_mission": {
                "mission_id": mission_id,
                "waypoints": [
                    # Takeoff command - fixed-wing için gerekli
                    {
                        "command": "MAV_CMD_NAV_TAKEOFF",
                        "lat": 47.3980,
                        "lon": 8.5456,
                        "alt": 40.0,
                        "min_pitch": 10.0,
                        "yaw_deg": 0.0
                    },
                    # Hız değişikliği - 20 m/s
                    {
                        "command": "MAV_CMD_DO_CHANGE_SPEED",
                        "speed": 20.0
                    },
                    # İkinci waypoint - kuzeye doğru
                    {
                        "command": "MAV_CMD_NAV_WAYPOINT",
                        "lat": 47.4000,
                        "lon": 8.5446,
                        "alt": 40.0,
                        "is_fly_through": True,
                        "acceptance_radius": 5.0
                    },
                    # Üçüncü waypoint - doğuya doğru
                    {
                        "command": "MAV_CMD_NAV_WAYPOINT",
                        "lat": 47.4000,
                        "lon": 8.5480,
                        "alt": 40.0,
                        "is_fly_through": True,
                        "acceptance_radius": 5.0
                    },
                    # Hız düşür - iniş için
                    {
                        "command": "MAV_CMD_DO_CHANGE_SPEED",
                        "speed": 15.0
                    },
                    # Loiter to alt - yükseklik kaybı
                    {
                        "command": "MAV_CMD_NAV_LOITER_TO_ALT",
                        "lat": 47.3990,
                        "lon": 8.5468,
                        "alt": 8.0,
                        "loiter_radius": 50.0,
                        "heading_required": 0.0,
                        "exit_xtrack": 1.0
                    },
                    # Final approach - son waypoint

                    ## Hız düşür - landing için
                    {
                        "command": "MAV_CMD_DO_CHANGE_SPEED",
                        "speed": 10.0
                    },
                    # Landing
                    {
                        "command": "MAV_CMD_NAV_LAND",
                        "lat": 47.3980,
                        "lon": 8.5456,
                        "yaw_deg": 90.0
                    }
                ]
            }
        }
        
        print(f"\n📡 RAW Mission gönderiliyor (ID: {mission_id})")
        print(f"   Waypoint sayısı: {len(mission_data['raw_mission']['waypoints'])}")
        print(f"   ⚠️  Son komut: MAV_CMD_NAV_LAND")
        print(f"   ⚠️  Hız değişiklikleri: MAV_CMD_DO_CHANGE_SPEED")
        print(f"   ⚠️  Loiter to alt: MAV_CMD_NAV_LOITER_TO_ALT")
        return self.send_json(mission_data)

    def send_command(self, cmd_type, **params):
        """Komut gönder"""
        command_data = {
            "command": {
                "type": cmd_type,
                **params
            }
        }
        print(f"\n🔧 Komut: {cmd_type.upper()}")
        return self.send_json(command_data)
    
    def close(self):
        """Bağlantıyı kapat"""
        if self.socket:
            self.socket.close()
            print("\n✓ Bağlantı kapatıldı")

def main():
    print("=" * 70)
    print("GCS Test Client - Fixed Wing RAW Mission Test")
    print("=" * 70)
    
    mission_id = "fw_raw_mission"
    
    client = GCSTestClient(host='localhost', port=1410)
    
    if not client.connect():
        print("\n✗ Sunucuya bağlanılamadı!")
        print("  Alkaran uygulamasının çalıştığından emin olun.")
        return 1
    
    try:
        print("\n" + "-" * 70)
        print("ADIM 1: RAW Mission Gönder")
        print("-" * 70)
        time.sleep(0.5)
        if not client.send_raw_mission(mission_id):
            return 1
        
        print("\n" + "-" * 70)
        print("ADIM 2: Mission Upload (drone'a yükle)")
        print("-" * 70)
        time.sleep(2)
        if not client.send_command("mission_upload", mission_id=mission_id):
            return 1
        
        print("\n" + "-" * 70)
        print("ADIM 3: Mission Start (auto-arm yapacak)")
        print("-" * 70)
        time.sleep(2)
        if not client.send_command("mission_start", mission_id=mission_id):
            return 1
        
        print("\n" + "=" * 70)
        print("✓ TÜM KOMUTLAR GÖNDERİLDİ!")
        print("=" * 70)
        print("\n📌 NOTLAR:")
        print("   • RAW Mission PX4'e yüklendi ve başlatıldı")
        print("   • Mission içeriği:")
        print("     - Waypoint'ler: MAV_CMD_NAV_WAYPOINT")
        print("     - Hız değişiklikleri: MAV_CMD_DO_CHANGE_SPEED (20, 15, 10 m/s)")
        print("     - Loiter: MAV_CMD_NAV_LOITER_TO_ALT (10m yükseklik)")
        print("     - Landing: MAV_CMD_NAV_LAND")
        print("   • PX4 auto-arming yapacak (Mission modu)")
        print("   • ESC failsafe varsa: make px4_sitl gazebo-classic DONT_RUN=1")
        print("   • Veya QGC'den ARM yapıp mission start edin")
        print("\nBağlantı 30 saniye açık... (Ctrl+C ile çıkış)")
        
        time.sleep(30)
        
    except KeyboardInterrupt:
        print("\n\n⚠️  Kullanıcı tarafından durduruldu")
    except Exception as e:
        print(f"\n✗ Hata: {e}")
        import traceback
        traceback.print_exc()
        return 1
    finally:
        client.close()
    
    print("\n" + "=" * 70)
    print("Test tamamlandı")
    print("=" * 70)
    return 0

if __name__ == "__main__":
    sys.exit(main())
