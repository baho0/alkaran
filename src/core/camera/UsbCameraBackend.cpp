#include "UsbCameraBackend.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ALKARAN_HAVE_JPEG
#include <csetjmp>
#include <jpeglib.h>
#endif

namespace fs = std::filesystem;

namespace {

// V4L2 ioctl'leri sinyal kesintisinde EINTR ile doner; bu bir hata degildir.
int xioctl(int fd, unsigned long request, void* arg) {
    int result = 0;
    do {
        result = ::ioctl(fd, request, arg);
    } while (result == -1 && errno == EINTR);
    return result;
}

std::string fourccToString(std::uint32_t fourcc) {
    std::string text;
    for (int i = 0; i < 4; ++i) {
        const char c = static_cast<char>((fourcc >> (8 * i)) & 0xFF);
        text += (c >= 32 && c < 127) ? c : '?';
    }
    return text;
}

// Cihazin gercekten goruntu yakalayabildigini soyleyen yetenek maskesi.
// V4L2_CAP_DEVICE_CAPS varsa dugume ozel yetenekler kullanilmali; aksi halde
// bir donanimin tum dugumleri ayni maskeyi bildirir ve mesela kod cozucu
// (M2M) dugumu de "yakalama yapabilir" gibi gorunur.
std::uint32_t deviceCaps(const v4l2_capability& cap) {
    return (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
}

bool isCaptureDevice(std::uint32_t caps) {
    if ((caps & V4L2_CAP_VIDEO_CAPTURE) == 0) {
        return false;
    }
    if ((caps & V4L2_CAP_STREAMING) == 0) {
        return false;
    }
    // Kodlayici/kod cozucu (mem2mem) dugumleri kamera degildir.
    if (caps & (V4L2_CAP_VIDEO_M2M | V4L2_CAP_VIDEO_M2M_MPLANE)) {
        return false;
    }
    return true;
}

// --- MJPEG cerceve temizligi ------------------------------------------------
//
// Ucuz UVC kameralarin bir kismi Huffman tablosunu (DHT) cerceveye koymaz:
// MJPEG akisinda tablo sabit kabul edildigi icin gereksizdir. Ama cerceveyi
// tek basina bir .jpg dosyasi olarak yazdigimiz an standart disi olur ve pek
// cok goruntuleyici (ve GCS tarafi) dosyayi acamaz. Eksikse asagidaki standart
// tablolar SOS'tan hemen once eklenir.
constexpr std::uint8_t kStandardHuffmanTables[] = {
    0xFF, 0xC4, 0x01, 0xA2, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02,
    0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x01, 0x00, 0x03,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x0A, 0x0B, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
    0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04,
    0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22,
    0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23, 0x42, 0xB1, 0xC1, 0x15,
    0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17,
    0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36,
    0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A,
    0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66,
    0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
    0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95,
    0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8,
    0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2,
    0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5,
    0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7,
    0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9,
    0xFA, 0x11, 0x00, 0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05,
    0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00, 0x01, 0x02, 0x03, 0x11, 0x04,
    0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22,
    0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33,
    0x52, 0xF0, 0x15, 0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25,
    0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x35, 0x36,
    0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A,
    0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66,
    0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
    0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94,
    0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
    0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA,
    0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4,
    0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7,
    0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA
};

// Cercevenin sonundaki EOI (FFD9) isaretini bulur; donus degeri isaret dahil
// gercek JPEG uzunlugudur, bulunamazsa 0. Surucu bytesused'i tampon boyutuna
// yuvarlayabilir ve EOI'den sonrasi dolgu baytlaridir.
std::size_t findEndOfImage(const std::uint8_t* data, std::size_t size) {
    for (std::size_t i = size; i >= 2; --i) {
        if (data[i - 2] == 0xFF && data[i - 1] == 0xD9) {
            return i;
        }
    }
    return 0;
}

// Isaretleri gezip DHT var mi ve SOS nerede baslıyor onu bulur.
bool scanJpegMarkers(const std::uint8_t* data, std::size_t size, bool& hasDht,
                     std::size_t& sosOffset) {
    hasDht = false;
    sosOffset = 0;
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        return false;
    }

    std::size_t p = 2;
    while (p + 1 < size) {
        if (data[p] != 0xFF) {
            return false; // isaret hizasi bozuk
        }
        const std::uint8_t marker = data[p + 1];
        if (marker == 0xFF) {
            ++p; // dolgu bayti
            continue;
        }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            p += 2; // uzunluk tasimayan isaretler
            continue;
        }
        if (marker == 0xD9) {
            return false; // taramaya gelmeden bitti
        }
        if (p + 3 >= size) {
            return false;
        }
        const std::size_t length = (static_cast<std::size_t>(data[p + 2]) << 8) | data[p + 3];
        if (length < 2 || p + 2 + length > size) {
            return false;
        }
        if (marker == 0xC4) {
            hasDht = true;
        }
        if (marker == 0xDA) {
            sosOffset = p;
            return true;
        }
        p += 2 + length;
    }
    return false;
}

#ifdef ALKARAN_HAVE_JPEG
// libjpeg'in varsayilan hata isleyicisi exit() cagirir. Bir ucus yazilimini
// bozuk bir kare yuzunden kaybetmemek icin hatayi yakalayip normal donuyoruz.
struct JpegErrorGuard {
    jpeg_error_mgr mgr; // ILK uye olmali: cinfo->err bu adrese isaret eder
    std::jmp_buf escape;
    char message[JMSG_LENGTH_MAX] = {0};
};

void jpegErrorExit(j_common_ptr cinfo) {
    auto* guard = reinterpret_cast<JpegErrorGuard*>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, guard->message);
    std::longjmp(guard->escape, 1);
}

unsigned char clamp8(int value) {
    return static_cast<unsigned char>(value < 0 ? 0 : (value > 255 ? 255 : value));
}
#endif // ALKARAN_HAVE_JPEG

} // namespace

UsbCameraBackend::UsbCameraBackend(const CameraConfig& config, const std::atomic<bool>& appRunning)
    : _config(config), _app_running(appRunning) {}

UsbCameraBackend::~UsbCameraBackend() {
    shutdown();
}

// /dev/video* taranir. USB veriyoluna bagli olan oncelenir: Raspberry Pi'de
// seritli kamera da bir /dev/video dugumu olusturur ve onu acmak "usb" secimini
// sessizce CSI kameraya cevirirdi.
std::string UsbCameraBackend::autodetectDevice() {
    std::string usb_match;
    std::string any_match;

    for (int i = 0; i < 64; ++i) {
        const std::string path = "/dev/video" + std::to_string(i);
        struct stat st{};
        if (::stat(path.c_str(), &st) != 0) {
            continue;
        }
        const int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }

        v4l2_capability cap{};
        bool capture = false;
        bool usb = false;
        if (xioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
            capture = isCaptureDevice(deviceCaps(cap));
            const std::string bus(reinterpret_cast<const char*>(cap.bus_info));
            usb = bus.rfind("usb-", 0) == 0;
        }
        ::close(fd);

        if (!capture) {
            continue;
        }
        if (usb && usb_match.empty()) {
            usb_match = path;
        }
        if (any_match.empty()) {
            any_match = path;
        }
    }

    return usb_match.empty() ? any_match : usb_match;
}

bool UsbCameraBackend::initialize() {
    _device = _config.usb.device;
    if (_device.empty()) {
        _device = autodetectDevice();
        if (_device.empty()) {
            std::cerr << "UsbCameraBackend: No V4L2 capture device found under /dev/video*. "
                         "Plug the camera in, or set camera.usb.device explicitly. If the device "
                         "is plugged in, the user running Alkaran must be in the 'video' group "
                         "(check with: id -nG).\n";
            return false;
        }
        std::cout << "UsbCameraBackend: Autodetected " << _device << ".\n";
    }

    if (::access(_device.c_str(), R_OK | W_OK) != 0) {
        std::cerr << "UsbCameraBackend: Cannot access " << _device << ": " << std::strerror(errno)
                  << ". The user running Alkaran must be in the 'video' group (id -nG).\n";
        return false;
    }

#ifndef ALKARAN_HAVE_JPEG
    if (_config.usb.format == "YUYV") {
        std::cerr << "UsbCameraBackend: camera.usb.format is 'YUYV' but Alkaran was built without "
                     "libjpeg, so raw frames cannot be compressed. Install libjpeg-dev and "
                     "rebuild, or use 'MJPG'/'auto'.\n";
        return false;
    }
#endif

    _next_index = nextPhotoIndex(_config.output_dir);
    return true;
}

std::string UsbCameraBackend::describe() const {
    std::ostringstream out;
    out << "USB camera " << _device;
    if (_pixel_format != 0) {
        out << " (" << fourccToString(_pixel_format) << " " << _actual_width << "x"
            << _actual_height << ")";
    }
    return out.str();
}

bool UsbCameraBackend::openDevice(std::string& error) {
    _fd = ::open(_device.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (_fd < 0) {
        error = "could not open " + _device + ": " + std::strerror(errno);
        return false;
    }

    v4l2_capability cap{};
    if (xioctl(_fd, VIDIOC_QUERYCAP, &cap) != 0) {
        error = _device + " is not a V4L2 device (VIDIOC_QUERYCAP: " + std::strerror(errno) + ")";
        return false;
    }
    if (!isCaptureDevice(deviceCaps(cap))) {
        error = _device + " (" + reinterpret_cast<const char*>(cap.card) +
                ") is not a streaming video capture device";
        return false;
    }

    std::cout << "UsbCameraBackend: Opened " << _device << " - "
              << reinterpret_cast<const char*>(cap.card) << " on "
              << reinterpret_cast<const char*>(cap.bus_info) << ".\n";
    return true;
}

bool UsbCameraBackend::trySetFormat(std::uint32_t fourcc, std::string& error) {
    v4l2_format fmt{};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = static_cast<__u32>(_config.usb.width);
    fmt.fmt.pix.height = static_cast<__u32>(_config.usb.height);
    fmt.fmt.pix.pixelformat = fourcc;
    fmt.fmt.pix.field = V4L2_FIELD_ANY;

    if (xioctl(_fd, VIDIOC_S_FMT, &fmt) != 0) {
        error = "VIDIOC_S_FMT(" + fourccToString(fourcc) + ") failed on " + _device + ": " +
                std::strerror(errno);
        return false;
    }
    // Surucu istenen formati desteklemiyorsa hata dondurmez, sessizce baska bir
    // formata cevirir. Ne aldigimizi kontrol etmezsek MJPEG sandigimiz kareyi
    // ham veri olarak .jpg diye yazariz.
    if (fmt.fmt.pix.pixelformat != fourcc) {
        error = _device + " does not support " + fourccToString(fourcc) + " (driver offered " +
                fourccToString(fmt.fmt.pix.pixelformat) + ")";
        return false;
    }

    _pixel_format = fmt.fmt.pix.pixelformat;
    _actual_width = static_cast<int>(fmt.fmt.pix.width);
    _actual_height = static_cast<int>(fmt.fmt.pix.height);
    return true;
}

bool UsbCameraBackend::negotiateFormat(std::string& error) {
    const std::string& wanted = _config.usb.format;

    bool ok = false;
    if (wanted == "MJPG") {
        ok = trySetFormat(V4L2_PIX_FMT_MJPEG, error);
    } else if (wanted == "YUYV") {
        ok = trySetFormat(V4L2_PIX_FMT_YUYV, error);
    } else {
        // auto: kamera JPEG'i kendi uretiyorsa onu al - hem USB bant genisligi
        // hem de CPU acisindan acik ara en ucuzu.
        std::string mjpeg_error;
        ok = trySetFormat(V4L2_PIX_FMT_MJPEG, mjpeg_error) ||
             trySetFormat(V4L2_PIX_FMT_JPEG, mjpeg_error);
        if (!ok) {
#ifdef ALKARAN_HAVE_JPEG
            std::cout << "UsbCameraBackend: " << mjpeg_error
                      << "; falling back to YUYV (frames will be JPEG-compressed on the CPU).\n";
            ok = trySetFormat(V4L2_PIX_FMT_YUYV, error);
#else
            error = mjpeg_error +
                    ". YUYV fallback needs libjpeg, which this build does not have; install "
                    "libjpeg-dev and rebuild.";
#endif
        }
    }

    if (!ok) {
        return false;
    }

    if (_actual_width != _config.usb.width || _actual_height != _config.usb.height) {
        std::cout << "UsbCameraBackend: " << _device << " does not offer " << _config.usb.width
                  << "x" << _config.usb.height << "; using the closest mode " << _actual_width
                  << "x" << _actual_height << ".\n";
    }

    applyFrameRate();
    return true;
}

void UsbCameraBackend::applyFrameRate() {
    if (_config.usb.fps <= 0) {
        return;
    }

    v4l2_streamparm parm{};
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(_fd, VIDIOC_G_PARM, &parm) != 0) {
        return;
    }
    if ((parm.parm.capture.capability & V4L2_CAP_TIMEPERFRAME) == 0) {
        std::cout << "UsbCameraBackend: " << _device
                  << " does not allow setting the frame rate; using its default.\n";
        return;
    }

    parm.parm.capture.timeperframe.numerator = 1;
    parm.parm.capture.timeperframe.denominator = static_cast<__u32>(_config.usb.fps);
    if (xioctl(_fd, VIDIOC_S_PARM, &parm) != 0) {
        std::cout << "UsbCameraBackend: Could not set " << _config.usb.fps << " fps on " << _device
                  << " (" << std::strerror(errno) << "); using the driver default.\n";
        return;
    }

    const auto& tpf = parm.parm.capture.timeperframe;
    if (tpf.numerator > 0 && tpf.denominator > 0) {
        const double actual = static_cast<double>(tpf.denominator) / tpf.numerator;
        if (std::fabs(actual - _config.usb.fps) > 0.5) {
            std::cout << "UsbCameraBackend: " << _device << " clamped the frame rate to " << actual
                      << " fps.\n";
        }
    }
}

bool UsbCameraBackend::mapBuffers(std::string& error) {
    v4l2_requestbuffers req{};
    req.count = static_cast<__u32>(_config.usb.buffer_count);
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;

    if (xioctl(_fd, VIDIOC_REQBUFS, &req) != 0) {
        error = "VIDIOC_REQBUFS failed on " + _device + ": " + std::strerror(errno);
        return false;
    }
    if (req.count < 2) {
        error = _device + " granted only " + std::to_string(req.count) +
                " capture buffers; at least 2 are needed to stream without stalling";
        return false;
    }

    for (__u32 i = 0; i < req.count; ++i) {
        v4l2_buffer buf{};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (xioctl(_fd, VIDIOC_QUERYBUF, &buf) != 0) {
            error = "VIDIOC_QUERYBUF failed on " + _device + ": " + std::strerror(errno);
            return false;
        }

        void* start = ::mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, _fd,
                             static_cast<off_t>(buf.m.offset));
        if (start == MAP_FAILED) {
            error = "mmap of capture buffer failed on " + _device + ": " + std::strerror(errno);
            return false;
        }
        _buffers.push_back(MappedBuffer{start, buf.length});
    }
    return true;
}

bool UsbCameraBackend::startStreaming(std::string& error) {
    for (std::size_t i = 0; i < _buffers.size(); ++i) {
        v4l2_buffer buf{};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = static_cast<__u32>(i);
        if (xioctl(_fd, VIDIOC_QBUF, &buf) != 0) {
            error = "VIDIOC_QBUF failed on " + _device + ": " + std::strerror(errno);
            return false;
        }
    }

    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(_fd, VIDIOC_STREAMON, &type) != 0) {
        error = "VIDIOC_STREAMON failed on " + _device + ": " + std::strerror(errno);
        return false;
    }

    _grabbing = true;
    _grabber = std::thread([this]() { grabLoop(); });
    return true;
}

void UsbCameraBackend::teardown() {
    _grabbing = false;
    _frame_cv.notify_all();
    if (_grabber.joinable()) {
        _grabber.join();
    }

    if (_fd >= 0) {
        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(_fd, VIDIOC_STREAMOFF, &type);
    }

    for (const auto& buffer : _buffers) {
        if (buffer.start != nullptr && buffer.start != MAP_FAILED) {
            ::munmap(buffer.start, buffer.length);
        }
    }
    _buffers.clear();

    if (_fd >= 0) {
        ::close(_fd);
        _fd = -1;
    }

    _ready = false;
    _device_error = false;
    _pixel_format = 0;
}

void UsbCameraBackend::shutdown() {
    teardown();
}

bool UsbCameraBackend::ensureRunning() {
    if (_fd >= 0 && _grabbing && !_device_error) {
        return true;
    }
    if (_fd >= 0) {
        std::cerr << "UsbCameraBackend: Capture on " << _device
                  << " stopped; reopening the device.\n";
        teardown();
    }

    // Basarisiz denemelerde geri cekil (2s, 4s, ... en fazla 30s): kablosu
    // cikmis bir kamera icin saniyede onlarca kez open/ioctl denemeyelim.
    if (_open_failures > 0) {
        const int backoff_s = std::min(30, 1 << std::min(_open_failures, 5));
        std::cerr << "UsbCameraBackend: Retrying " << _device << " in " << backoff_s
                  << "s (attempt " << (_open_failures + 1) << ").\n";
        for (int i = 0; i < backoff_s * 10 && _app_running; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!_app_running) {
            return false;
        }
    }

    std::string error;
    if (!openDevice(error) || !negotiateFormat(error) || !mapBuffers(error) ||
        !startStreaming(error)) {
        std::cerr << "UsbCameraBackend: " << error << "\n";
        teardown();
        ++_open_failures;
        return false;
    }

    // Isinma: UVC kameralarda pozlama/beyaz dengesi kamera icinde calisir ve
    // akis basladiktan sonra oturur. En az bir kare gelmis olmasini da sart
    // kosuyoruz - cihaz acilip hic kare vermiyorsa (besleme/kablo sorunu)
    // bunu ilk cekimde degil simdi ogrenmek isteriz.
    const int warmup_ms = std::max(0, _config.usb.warmup_ms);
    const int give_up_ms = std::max(warmup_ms, 3000);
    const auto start = std::chrono::steady_clock::now();
    while (_app_running && !_device_error) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - start)
                                 .count();
        if (_ready && elapsed >= warmup_ms) {
            break;
        }
        if (elapsed >= give_up_ms) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    if (!_ready || _device_error) {
        std::cerr << "UsbCameraBackend: " << _device
                  << " opened but delivered no frames within " << give_up_ms
                  << " ms; treating it as unusable.\n";
        teardown();
        ++_open_failures;
        return false;
    }

    _open_failures = 0;
    std::cout << "UsbCameraBackend: " << describe()
              << " is streaming; captures will not cold-start.\n";
    return true;
}

// Kareleri surekli tuketir. Tuketilmezse tamponlar dolar, surucu yeni kare
// yazmayi birakir ve cekim aninda elimizde saniyeler oncesine ait bir kare
// kalir - konumu artik dogru olmayan bir fotograf demektir.
void UsbCameraBackend::grabLoop() {
    int consecutive_timeouts = 0;

    while (_grabbing) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(_fd, &fds);
        timeval tv{0, 200000}; // 200 ms

        const int ready = ::select(_fd + 1, &fds, nullptr, nullptr, &tv);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "UsbCameraBackend: select() on " << _device
                      << " failed: " << std::strerror(errno) << "\n";
            _device_error = true;
            break;
        }
        if (ready == 0) {
            // 5 saniye boyunca tek kare gelmediyse cihaz dusmustur (kablo
            // cikti, hub reset attı); yeniden acmak icin donguden cikilir.
            if (++consecutive_timeouts >= 25) {
                std::cerr << "UsbCameraBackend: No frames from " << _device
                          << " for 5 s; the device stopped streaming.\n";
                _device_error = true;
                break;
            }
            continue;
        }
        consecutive_timeouts = 0;

        v4l2_buffer buf{};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        if (xioctl(_fd, VIDIOC_DQBUF, &buf) != 0) {
            if (errno == EAGAIN) {
                continue;
            }
            std::cerr << "UsbCameraBackend: VIDIOC_DQBUF failed on " << _device << ": "
                      << std::strerror(errno) << "\n";
            _device_error = true;
            break;
        }

        // Kare yalnizca bir cekim beklerken kopyalanir; aksi halde 30 fps'te
        // bosuna onlarca MB/s kopyalanirdi.
        if (buf.index < _buffers.size() && buf.bytesused > 0 &&
            (buf.flags & V4L2_BUF_FLAG_ERROR) == 0) {
            std::lock_guard<std::mutex> lock(_frame_mutex);
            if (_want_frame) {
                const auto* data = static_cast<const std::uint8_t*>(_buffers[buf.index].start);
                _frame.assign(data, data + buf.bytesused);
                _want_frame = false;
                _frame_ready = true;
                _frame_cv.notify_all();
            }
        }
        _ready = true;

        if (xioctl(_fd, VIDIOC_QBUF, &buf) != 0) {
            std::cerr << "UsbCameraBackend: VIDIOC_QBUF failed on " << _device << ": "
                      << std::strerror(errno) << "\n";
            _device_error = true;
            break;
        }
    }

    _ready = false;
    // Kare bekleyen bir cekim varsa sonsuza dek beklemesin.
    {
        std::lock_guard<std::mutex> lock(_frame_mutex);
        _want_frame = false;
    }
    _frame_cv.notify_all();
}

bool UsbCameraBackend::capture(std::string& outPath, std::string& error) {
    if (_fd < 0 || !_grabbing) {
        error = "usb camera is not streaming";
        return false;
    }

    std::vector<std::uint8_t> frame;
    {
        std::unique_lock<std::mutex> lock(_frame_mutex);
        _frame_ready = false;
        _want_frame = true;
        const bool signalled = _frame_cv.wait_for(
            lock, std::chrono::milliseconds(_config.capture_timeout_ms), [this]() {
                return _frame_ready || !_grabbing || _device_error || !_app_running;
            });

        if (!_frame_ready) {
            _want_frame = false;
            error = signalled ? "usb camera stopped delivering frames"
                              : "timed out waiting for a frame from the usb camera";
            return false;
        }
        frame.swap(_frame);
    }

    char name[64];
    std::snprintf(name, sizeof(name), kPhotoFilePattern, _next_index);
    const std::string path = (fs::path(_config.output_dir) / name).string();

    if (!writeFrame(frame, path, error)) {
        return false;
    }

    ++_next_index;
    outPath = path;
    return true;
}

bool UsbCameraBackend::writeFrame(const std::vector<std::uint8_t>& frame, const std::string& path,
                                  std::string& error) const {
    if (_pixel_format == V4L2_PIX_FMT_MJPEG || _pixel_format == V4L2_PIX_FMT_JPEG) {
        return writeMjpeg(frame, path, error);
    }
    if (_pixel_format == V4L2_PIX_FMT_YUYV) {
        return writeYuyvAsJpeg(frame, path, error);
    }
    error = "unsupported pixel format " + fourccToString(_pixel_format);
    return false;
}

bool UsbCameraBackend::writeMjpeg(const std::vector<std::uint8_t>& frame, const std::string& path,
                                  std::string& error) {
    if (frame.size() < 4 || frame[0] != 0xFF || frame[1] != 0xD8) {
        error = "usb camera delivered a frame without a JPEG start marker";
        return false;
    }

    std::size_t end = findEndOfImage(frame.data(), frame.size());
    const bool append_eoi = (end == 0);
    if (append_eoi) {
        end = frame.size();
    }

    bool has_dht = false;
    std::size_t sos = 0;
    const bool parsed = scanJpegMarkers(frame.data(), end, has_dht, sos);

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "could not open " + path + " for writing";
        return false;
    }

    if (parsed && !has_dht) {
        out.write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(sos));
        out.write(reinterpret_cast<const char*>(kStandardHuffmanTables),
                  static_cast<std::streamsize>(sizeof(kStandardHuffmanTables)));
        out.write(reinterpret_cast<const char*>(frame.data() + sos),
                  static_cast<std::streamsize>(end - sos));
    } else {
        out.write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(end));
    }

    if (append_eoi) {
        const char eoi[2] = {static_cast<char>(0xFF), static_cast<char>(0xD9)};
        out.write(eoi, 2);
    }

    out.flush();
    if (!out) {
        error = "writing " + path + " failed";
        return false;
    }
    return true;
}

#ifdef ALKARAN_HAVE_JPEG

bool UsbCameraBackend::writeYuyvAsJpeg(const std::vector<std::uint8_t>& frame,
                                       const std::string& path, std::string& error) const {
    const std::size_t expected =
        static_cast<std::size_t>(_actual_width) * static_cast<std::size_t>(_actual_height) * 2;
    if (frame.size() < expected) {
        error = "short YUYV frame (" + std::to_string(frame.size()) + " of " +
                std::to_string(expected) + " bytes)";
        return false;
    }

    FILE* out = std::fopen(path.c_str(), "wb");
    if (out == nullptr) {
        error = "could not open " + path + " for writing: " + std::strerror(errno);
        return false;
    }

    JpegErrorGuard guard;
    jpeg_compress_struct cinfo;
    cinfo.err = jpeg_std_error(&guard.mgr);
    guard.mgr.error_exit = &jpegErrorExit;

    std::vector<unsigned char> row(static_cast<std::size_t>(_actual_width) * 3, 0);
    volatile bool created = false;

    if (setjmp(guard.escape) != 0) {
        if (created) {
            jpeg_destroy_compress(&cinfo);
        }
        std::fclose(out);
        std::remove(path.c_str());
        error = std::string("libjpeg: ") + guard.message;
        return false;
    }

    jpeg_create_compress(&cinfo);
    created = true;
    jpeg_stdio_dest(&cinfo, out);

    cinfo.image_width = static_cast<JDIMENSION>(_actual_width);
    cinfo.image_height = static_cast<JDIMENSION>(_actual_height);
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, _config.quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    while (cinfo.next_scanline < cinfo.image_height) {
        const std::uint8_t* src = frame.data() + static_cast<std::size_t>(cinfo.next_scanline) *
                                                     static_cast<std::size_t>(_actual_width) * 2;
        // YUYV: iki piksel bir Y ciftini ve ortak bir U/V cifti paylasir.
        // Katsayilar ITU-R BT.601, 16 bit sabit nokta.
        for (int x = 0; x + 1 < _actual_width; x += 2) {
            const int y0 = src[2 * x];
            const int u = static_cast<int>(src[2 * x + 1]) - 128;
            const int y1 = src[2 * x + 2];
            const int v = static_cast<int>(src[2 * x + 3]) - 128;

            const int r_off = (91881 * v) >> 16;
            const int g_off = (-22554 * u - 46802 * v) >> 16;
            const int b_off = (116130 * u) >> 16;

            row[3 * x + 0] = clamp8(y0 + r_off);
            row[3 * x + 1] = clamp8(y0 + g_off);
            row[3 * x + 2] = clamp8(y0 + b_off);
            row[3 * x + 3] = clamp8(y1 + r_off);
            row[3 * x + 4] = clamp8(y1 + g_off);
            row[3 * x + 5] = clamp8(y1 + b_off);
        }

        JSAMPROW row_pointer = row.data();
        jpeg_write_scanlines(&cinfo, &row_pointer, 1);
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);

    const bool write_error = (std::ferror(out) != 0);
    std::fclose(out);
    if (write_error) {
        error = "writing " + path + " failed";
        return false;
    }
    return true;
}

#else // ALKARAN_HAVE_JPEG

bool UsbCameraBackend::writeYuyvAsJpeg(const std::vector<std::uint8_t>& frame,
                                       const std::string& path, std::string& error) const {
    (void)frame;
    (void)path;
    error = "camera delivered raw YUYV but Alkaran was built without libjpeg (install "
            "libjpeg-dev and rebuild)";
    return false;
}

#endif // ALKARAN_HAVE_JPEG
