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


def say(*args):
    """Her satiri hemen bastir - takilirsa nerede takildigi gorunsun."""
    print(*args, flush=True)


def find_binary():
    for name in ("rpicam-still", "libcamera-still"):
        path = shutil.which(name)
        if path:
            return name
    return None


# Kamerayi tutabilecek surecler. Kamera tek kullanicilidir: bunlardan biri
# acikken yeni bir cekim suresiz bekler.
CAMERA_PROCESS_NAMES = {"rpicam-still", "rpicam-vid", "rpicam-hello", "rpicam-jpeg",
                        "libcamera-still", "libcamera-vid", "libcamera-hello",
                        "Alkaran"}


def camera_holders():
    # comm (calistirilabilir adi) ile eslestiriyoruz, tam arguman satiriyla
    # degil: aksi halde yolunda "alkaran" gecen bir kabuk komutu bile
    # yanlislikla eslesir.
    try:
        out = subprocess.run(["ps", "-eo", "pid=,comm="], capture_output=True,
                             timeout=10).stdout.decode(errors="replace")
    except (OSError, subprocess.SubprocessError):
        return []

    holders = []
    skip = {os.getpid(), os.getppid()}
    for line in out.splitlines():
        parts = line.split(None, 1)
        if len(parts) != 2 or not parts[0].isdigit():
            continue
        pid, comm = int(parts[0]), parts[1].strip()
        if pid in skip or comm not in CAMERA_PROCESS_NAMES:
            continue
        holders.append((str(pid), comm))
    return holders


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


def measure_cold(binary, outdir, count, w, h, immediate, timeout):
    """Her fotograf icin sureci bastan baslat - naif yaklasim."""
    times = []
    for i in range(count):
        path = os.path.join(outdir, f"cold_{'imm_' if immediate else ''}{i}.jpg")
        cmd = [binary, "-o", path, "-n", "--width", str(w), "--height", str(h)]
        if immediate:
            # En hizli soguk varyant: 3A yakinsamasini bekleme (pozlama bozuk olur)
            cmd += ["-t", "1", "--immediate"]
        say(f"  soguk #{i+1}/{count} calisiyor... (en fazla {timeout} s)")
        t0 = time.monotonic()
        try:
            result = subprocess.run(cmd, stdout=subprocess.DEVNULL,
                                    stderr=subprocess.PIPE, timeout=timeout)
        except subprocess.TimeoutExpired:
            say(f"  ZAMAN ASIMI ({timeout} s): {' '.join(cmd)}")
            say("  Kamerayi baska bir surec tutuyor olabilir. Kontrol:")
            say("      pgrep -af 'rpicam|libcamera|Alkaran'")
            return []
        if result.returncode != 0:
            say(f"  HATA (cikis kodu {result.returncode}):")
            say("  " + (result.stderr.decode(errors="replace").strip()[:600] or "(cikti yok)"))
            return []
        elapsed = time.monotonic() - t0
        times.append(elapsed)
        say(f"  soguk #{i+1}: {elapsed*1000:7.0f} ms")
    return times


def measure_warm(binary, outdir, count, w, h, timeout):
    """Alkaran'in yaklasimi: bir kez baslat, her cekimde SIGUSR1."""
    pattern = os.path.join(outdir, "warm_%04d.jpg")
    cmd = [
        binary, "--signal", "-t", "0", "-n",
        "-o", pattern,
        "--width", str(w), "--height", str(h),
        "--autofocus-mode", "manual", "--lens-position", "0.0",
    ]
    say(f"  kamera baslatiliyor: {' '.join(cmd)}")

    # stderr'i PIPE yerine dosyaya yonlendiriyoruz: uzun yasayan bir surecte
    # okunmayan bir PIPE 64 KB'ta dolar ve kamera surecini kalici olarak
    # blokler. (Alkaran'da cocuk /dev/null'a yazdigi icin bu sorun yok.)
    errlog = open(os.path.join(outdir, "warm_stderr.log"), "w+b")
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=errlog)

    def dump_err(limit=600):
        errlog.flush()
        errlog.seek(0)
        return errlog.read().decode(errors="replace").strip()[:limit] or "(cikti yok)"

    # Isinma: sensor akiyor + 3A yakinsiyor. BIR KEZ, uygulama acilisinda.
    warm_start = time.monotonic()
    time.sleep(3.0)
    if proc.poll() is not None:
        say(f"  HATA: kamera sureci basladigi gibi cikti (kod {proc.returncode}):")
        say("  " + dump_err())
        say("  Not: eski libcamera-still surumlerinde --autofocus-mode/--lens-position")
        say("       olmayabilir; --no-autofocus ile tekrar deneyin.")
        errlog.close()
        return [], 0.0
    warmup = time.monotonic() - warm_start
    say(f"  isinma tamam ({warmup:.1f} s) - bu maliyet SADECE bir kez odenir\n")

    times = []
    try:
        for i in range(count):
            path = pattern % i
            say(f"  sicak #{i+1}/{count} tetikleniyor...")
            t0 = time.monotonic()
            proc.send_signal(signal.SIGUSR1)
            if not wait_for_file(path, timeout=timeout):
                say(f"  sicak #{i+1}: ZAMAN ASIMI - dosya gelmedi ({path})")
                if proc.poll() is not None:
                    say(f"  kamera sureci oldu (kod {proc.returncode}): {dump_err()}")
                    break
                continue
            elapsed = time.monotonic() - t0
            times.append(elapsed)
            say(f"  sicak #{i+1}: {elapsed*1000:7.0f} ms")
            time.sleep(0.3)
    finally:
        if proc.poll() is None:
            proc.send_signal(signal.SIGUSR2)
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
        errlog.close()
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
    parser.add_argument("--timeout", type=int, default=40,
                        help="tek bir cekim icin en fazla bekleme (saniye)")
    parser.add_argument("--force", action="store_true",
                        help="kamerayi tutan baska surec olsa da devam et")
    args = parser.parse_args()

    binary = find_binary()
    if not binary:
        say("HATA: rpicam-still / libcamera-still bulunamadi.")
        say("      Raspberry Pi OS Bookworm: sudo apt install rpicam-apps")
        return 1

    say(f"Kamera araci : {binary}")
    say(f"Cozunurluk   : {args.width}x{args.height}")
    say(f"Cekim sayisi : {args.count} (her modda)")

    # Kamera tek kullanicilidir. Alkaran veya eski bir rpicam-still calisiyorsa
    # yeni cekim beklemede kalir - test "hicbir sey olmuyor" gibi gorunur.
    holders = camera_holders()
    if holders:
        say("\n!!! Kamerayi tutuyor olabilecek surecler bulundu:")
        for pid, cmdline in holders:
            say(f"      pid {pid}  ({cmdline})")
        say("    Kamera ayni anda tek surec tarafindan kullanilabilir; bunlar")
        say("    acikken olcum takilir. Once kapatin:")
        say(f"      kill {' '.join(pid for pid, _ in holders)}")
        if not args.force:
            say("\n    (yine de denemek icin --force ekleyin)")
            return 1
        say("    --force verildi, devam ediliyor...\n")

    say("\n--- algilanan kameralar ---")
    try:
        probe = subprocess.run([binary, "--list-cameras"], capture_output=True, timeout=20)
        say(probe.stdout.decode(errors="replace").strip()
            or probe.stderr.decode(errors="replace").strip() or "(cikti yok)")
    except subprocess.TimeoutExpired:
        say("ZAMAN ASIMI: --list-cameras yanit vermedi. Kamera baska bir surecte olabilir.")
        return 1

    est = args.count * 8 * 2 + args.count * 2 + 6
    say(f"\nToplam tahmini sure: ~{est} saniye. Her cekim ayri ayri raporlanir.\n")

    outdir = tempfile.mkdtemp(prefix="alkaran_bench_")
    try:
        say("=== 1) SOGUK: her fotografta surec yeniden baslatiliyor (dogru pozlama) ===")
        say("    Her cekim ~5-8 s surer (surec baslatma + 3A yakinsamasi).")
        cold = measure_cold(binary, outdir, args.count, args.width, args.height,
                            immediate=False, timeout=args.timeout)

        say("\n=== 2) SOGUK (--immediate): 3A beklemeden, en hizli soguk varyant ===")
        say("    NOT: pozlama/beyaz dengesi yakinsamadigi icin kareler bozuk cikar")
        cold_imm = measure_cold(binary, outdir, args.count, args.width, args.height,
                                immediate=True, timeout=args.timeout)

        say("\n=== 3) SICAK: Alkaran'in yaklasimi (surekli acik + SIGUSR1) ===")
        warm, warmup = measure_warm(binary, outdir, args.count, args.width, args.height,
                                    timeout=args.timeout)

        say("\n" + "=" * 62)
        say("SONUC")
        say("=" * 62)
        for line in (summary("soguk (tam)", cold),
                     summary("soguk (--immediate)", cold_imm),
                     summary("SICAK (Alkaran)", warm)):
            if line:
                say(line)

        if cold and warm:
            speedup = statistics.mean(cold) / statistics.mean(warm)
            saved = (statistics.mean(cold) - statistics.mean(warm)) * 1000
            say(f"\nSicak tutma {speedup:.1f}x daha hizli, fotograf basina {saved:.0f} ms kazanc.")
            say(f"Tek seferlik isinma bedeli: {warmup:.1f} s (uygulama acilisinda, ucustan cok once).")
        elif not warm:
            say("\nSicak olcum alinamadi - yukaridaki hata mesajina bakin.")

        if args.keep:
            say(f"\nDosyalar: {outdir}")
    finally:
        if not args.keep:
            shutil.rmtree(outdir, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
