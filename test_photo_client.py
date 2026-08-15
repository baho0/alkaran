#!/usr/bin/env python3
"""
Photo Stream Test Client
14002 portuna bağlanır, çekilen fotoğrafları alır ve diske kaydeder.

Protokol (her çekim için bir çerçeve):
    begin\\n
    {"type":"photo","name":"...","size":N, ...}\\n
    <tam olarak N bayt ham JPEG>
    end\\n

Çekim başarısız olursa fotoğraf yerine {"type":"error","reason":...} satırı
gelir, çerçeve yine "end" ile kapanır.

Kullanım:
    python3 test_photo_client.py [host] [port] [kayit_klasoru]
"""

import json
import os
import socket
import sys
import time


class PhotoStreamClient:
    def __init__(self, host='localhost', port=14002, out_dir='received_photos'):
        self.host = host
        self.port = port
        self.out_dir = out_dir
        self.socket = None
        self.stream = None
        self.photo_count = 0

    def connect(self):
        """Fotoğraf akış sunucusuna bağlan"""
        try:
            self.socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.socket.connect((self.host, self.port))
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
            # Buffered reader: readline() satırı, read(n) tam n baytı verir.
            self.stream = self.socket.makefile('rb')
            print(f"✓ Bağlantı başarılı: {self.host}:{self.port}")
            return True
        except Exception as e:
            print(f"✗ Bağlantı hatası: {e}")
            return False

    def read_line(self):
        """Newline ile biten bir kontrol satırı oku (bağlantı kapandıysa None)"""
        line = self.stream.readline()
        if not line:
            return None
        return line.decode('utf-8', errors='replace').strip()

    def read_exactly(self, size):
        """Tam olarak size bayt oku - JPEG sınırı sayarak bulunur"""
        data = self.stream.read(size)
        if data is None or len(data) != size:
            raise ConnectionError(
                f"Beklenen {size} bayt, gelen {0 if data is None else len(data)}")
        return data

    def save_photo(self, header, data):
        """Gelen JPEG'i diske yaz"""
        os.makedirs(self.out_dir, exist_ok=True)
        name = os.path.basename(header.get('name') or f"photo_{self.photo_count:05d}.jpg")
        path = os.path.join(self.out_dir, name)
        with open(path, 'wb') as f:
            f.write(data)

        complete = data[-2:] == b'\xff\xd9'
        print(f"  ✓ {name}: {len(data)} bayt -> {path}")
        print(f"    waypoint={header.get('waypoint_index')} "
              f"mission={header.get('mission_id')!r} "
              f"lat={header.get('lat')} lon={header.get('lon')} alt={header.get('alt')} "
              f"geotag={header.get('geotagged')}")
        if not complete:
            print("    ⚠ JPEG sonunda EOI (FFD9) yok - dosya eksik olabilir!")
        return path

    def handle_frame(self):
        """Bir 'begin' ... 'end' çerçevesini işle. False -> bağlantı bitti."""
        line = self.read_line()
        if line is None:
            return False
        if line == '':
            return True  # boş satır, yok say
        if line != 'begin':
            print(f"  ⚠ 'begin' bekleniyordu, gelen: {line!r}")
            return True

        started = time.time()
        print(f"\n[{time.strftime('%H:%M:%S')}] begin - çekim başladı")

        while True:
            line = self.read_line()
            if line is None:
                print("  ✗ Çerçeve ortasında bağlantı kapandı")
                return False

            if line == 'end':
                print(f"[{time.strftime('%H:%M:%S')}] end - çerçeve tamam "
                      f"({time.time() - started:.2f} sn)")
                return True

            if not line:
                continue

            try:
                header = json.loads(line)
            except json.JSONDecodeError:
                print(f"  ⚠ Çözümlenemeyen satır: {line!r}")
                continue

            kind = header.get('type')
            if kind == 'photo':
                data = self.read_exactly(int(header['size']))
                self.photo_count += 1
                self.save_photo(header, data)
            elif kind == 'error':
                print(f"  ✗ Çekim başarısız: {header.get('reason')} "
                      f"(waypoint={header.get('waypoint_index')})")
            else:
                print(f"  ? Bilinmeyen başlık: {header}")

    def run(self):
        """Bağlantı kopana kadar çerçeveleri al"""
        print(f"Fotoğraflar '{self.out_dir}' klasörüne kaydedilecek.")
        print("Çekim bekleniyor... (çıkmak için Ctrl+C)\n")
        try:
            while self.handle_frame():
                pass
        except KeyboardInterrupt:
            print("\nKullanıcı tarafından durduruldu.")
        except Exception as e:
            print(f"\n✗ Hata: {e}")
        finally:
            self.close()
        print(f"\nToplam {self.photo_count} fotoğraf alındı.")

    def close(self):
        if self.stream:
            self.stream.close()
            self.stream = None
        if self.socket:
            self.socket.close()
            self.socket = None


def main():
    host = sys.argv[1] if len(sys.argv) > 1 else 'localhost'
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 14002
    out_dir = sys.argv[3] if len(sys.argv) > 3 else 'received_photos'

    client = PhotoStreamClient(host, port, out_dir)
    if not client.connect():
        return 1
    client.run()
    return 0


if __name__ == '__main__':
    sys.exit(main())
