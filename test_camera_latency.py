#!/usr/bin/env python3
"""Gercek Raspberry Pi kamerasinda cekim gecikmesi olcumu.

Alkaran'in calismasina gerek yok - dogrudan rpicam-still'i olcer. Amac
"her fotografta yeniden baslatma" (soguk) ile Alkaran'in kullandigi
"surekli acik + SIGUSR1" (sicak) yaklasimini ayni donanimda karsilastirmak.

Kullanim (Raspberry Pi uzerinde):
    python3 test_camera_latency.py
    python3 test_camera_latency.py --count 10 --width 4608 --height 2592
"""

import argparse
import os
import shutil
import signal
import statistics
import subprocess
import sys
import tempfile
import time

IMX708_W, IMX708_H = 4608, 2592  # Camera Module 3 (Wide) tam cozunurluk


def find_binary():
    for name in ("rpicam-still", "libcamera-still"):
        path = shutil.which(name)
        if path:
            return name
    return None


def jpeg_complete(path):
    """Dosya tam yazilmis mi: boyut sabit + JPEG EOI (FFD9) isareti."""
    try:
        size1 = os.path.getsize(path)
    except OSError:
        return False
    if size1 < 4:
        return False
    time.sleep(0.02)
    try:
        if os.path.getsize(path) != size1:
            return False
        with open(path, "rb") as f:
            f.seek(-2, os.SEEK_END)
            return f.read(2) == b"\xff\xd9"
    except OSError:
        return False


def wait_for_file(path, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if os.path.exists(path) and jpeg_complete(path):
            return True
        time.sleep(0.005)
    return False


def measure_cold(binary, outdir, count, w, h, immediate):
    """Her fotograf icin sureci bastan baslat - naif yaklasim."""
    times = []
    for i in range(count):
        path = os.path.join(outdir, f"cold_{i}.jpg")
        cmd = [binary, "-o", path, "-n", "--width", str(w), "--height", str(h)]
        if immediate:
            # En hizli soguk varyant: 3A yakinsamasini bekleme (pozlama bozuk olur)
            cmd += ["-t", "1", "--immediate"]
        t0 = time.monotonic()
        result = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        if result.returncode != 0:
            print(f"  HATA: {result.stderr.decode()[:200]}")
            return []
        elapsed = time.monotonic() - t0
        times.append(elapsed)
        print(f"  soguk #{i+1}: {elapsed*1000:7.0f} ms")
    return times


def measure_warm(binary, outdir, count, w, h):
    """Alkaran'in yaklasimi: bir kez baslat, her cekimde SIGUSR1."""
    pattern = os.path.join(outdir, "warm_%04d.jpg")
    cmd = [
        binary, "--signal", "-t", "0", "-n",
        "-o", pattern,
        "--width", str(w), "--height", str(h),
        "--autofocus-mode", "manual", "--lens-position", "0.0",
    ]
    print(f"  kamera baslatiliyor: {' '.join(cmd)}")
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    # Isinma: sensor akiyor + 3A yakinsiyor. BIR KEZ, uygulama acilisinda.
    warm_start = time.monotonic()
    time.sleep(3.0)
    if proc.poll() is not None:
        err = proc.stderr.read().decode()[:400]
        print(f"  HATA: kamera sureci basladigi gibi cikti:\n{err}")
        return [], 0.0
    warmup = time.monotonic() - warm_start
    print(f"  isinma tamam ({warmup:.1f} s) - bu maliyet SADECE bir kez odenir\n")

    times = []
    try:
        for i in range(count):
            path = pattern % i
            t0 = time.monotonic()
            proc.send_signal(signal.SIGUSR1)
            if not wait_for_file(path, timeout=15):
                print(f"  sicak #{i+1}: ZAMAN ASIMI (dosya gelmedi: {path})")
                continue
            elapsed = time.monotonic() - t0
            times.append(elapsed)
            print(f"  sicak #{i+1}: {elapsed*1000:7.0f} ms")
            time.sleep(0.3)
    finally:
        proc.send_signal(signal.SIGUSR2)
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.terminate()
    return times, warmup


def summary(name, times):
    if not times:
        return None
    return (f"{name:22s} ort {statistics.mean(times)*1000:7.0f} ms   "
            f"min {min(times)*1000:7.0f}   max {max(times)*1000:7.0f}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--count", type=int, default=5, help="her modda cekim sayisi")
    parser.add_argument("--width", type=int, default=IMX708_W)
    parser.add_argument("--height", type=int, default=IMX708_H)
    parser.add_argument("--keep", action="store_true", help="cekilen dosyalari silme")
    args = parser.parse_args()

    binary = find_binary()
    if not binary:
        print("HATA: rpicam-still / libcamera-still bulunamadi.")
        print("      Raspberry Pi OS Bookworm: sudo apt install rpicam-apps")
        return 1

    print(f"Kamera araci : {binary}")
    print(f"Cozunurluk   : {args.width}x{args.height}")
    print(f"Cekim sayisi : {args.count}\n")

    probe = subprocess.run([binary, "--list-cameras"], capture_output=True)
    print("--- algilanan kameralar ---")
    print(probe.stdout.decode().strip() or probe.stderr.decode().strip())
    print()

    outdir = tempfile.mkdtemp(prefix="alkaran_bench_")
    try:
        print("=== 1) SOGUK: her fotografta surec yeniden baslatiliyor (dogru pozlama) ===")
        cold = measure_cold(binary, outdir, args.count, args.width, args.height, immediate=False)

        print("\n=== 2) SOGUK (--immediate): 3A beklemeden, en hizli soguk varyant ===")
        print("    NOT: pozlama/beyaz dengesi yakinsamadigi icin kareler bozuk cikar")
        cold_imm = measure_cold(binary, outdir, args.count, args.width, args.height, immediate=True)

        print("\n=== 3) SICAK: Alkaran'in yaklasimi (surekli acik + SIGUSR1) ===")
        warm, warmup = measure_warm(binary, outdir, args.count, args.width, args.height)

        print("\n" + "=" * 62)
        print("SONUC")
        print("=" * 62)
        for line in (summary("soguk (tam)", cold),
                     summary("soguk (--immediate)", cold_imm),
                     summary("SICAK (Alkaran)", warm)):
            if line:
                print(line)

        if cold and warm:
            speedup = statistics.mean(cold) / statistics.mean(warm)
            saved = (statistics.mean(cold) - statistics.mean(warm)) * 1000
            print(f"\nSicak tutma {speedup:.1f}x daha hizli, fotograf basina {saved:.0f} ms kazanc.")
            print(f"Tek seferlik isinma bedeli: {warmup:.1f} s (uygulama acilisinda, ucustan cok once).")

        if args.keep:
            print(f"\nDosyalar: {outdir}")
    finally:
        if not args.keep:
            shutil.rmtree(outdir, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
