/*
 * Copyright (C) 2026 The nikel-gki project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "IioSensor.h"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <log/log.h>

namespace nikel {
namespace sensors {
namespace {

constexpr const char* kIioRoot = "/sys/bus/iio/devices";

constexpr float kDefaultAccelScale = 0.000598f;   // m/s^2 per LSB
constexpr float kDefaultGyroScale = 0.001065f;    // rad/s per LSB
constexpr float kDefaultMagnScale = 0.001f;       // uT per LSB (0.00001 G * 100)
constexpr float kDefaultLightScale = 1.0f;        // lux per LSB
constexpr float kDefaultTempScale = 0.001f;       // degrees C per LSB (milli-C)

// nikel board mounting, derived from the stock vendor DT and confirmed by the
// live HAL:
//   cust_accel@0 { direction = <3>; }  -> Android = ( raw_y, -raw_x,  raw_z)
//   cust_gyro@0  { direction = <1>; }  -> same package as the accelerometer;
//                                        use the accelerometer rotation
//   cust_mag@0   { direction = <2>; }  -> Android = (-raw_x, -raw_y,  raw_z)
//
// The raw IIO attributes are in chip coordinates.  The kernel's bmi160 and
// yas5xx drivers only publish `in_mount_matrix`; they do not rotate the raw
// attributes, so the HAL applies the rotation here.
constexpr float kAccelGyroMount[3][3] = {
        {0.0f, 1.0f, 0.0f},
        {-1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
};

constexpr float kMagnetometerMount[3][3] = {
        {-1.0f, 0.0f, 0.0f},
        {0.0f, -1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
};

bool IsDigitOrSign(char c) {
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
}

// Parses the IIO mount matrix format: "a, b, c; d, e, f; g, h, i".
bool ParseMountMatrix(const char* text, float matrix[3][3]) {
    float values[9] = {0.0f};
    int count = 0;
    const char* cursor = text;
    while (*cursor != '\0' && count < 9) {
        while (*cursor != '\0' && !IsDigitOrSign(*cursor)) {
            ++cursor;
        }
        if (*cursor == '\0') {
            break;
        }
        char* end = nullptr;
        errno = 0;
        float value = std::strtof(cursor, &end);
        if (end == cursor || errno != 0) {
            return false;
        }
        values[count++] = value;
        cursor = end;
    }
    if (count != 9) {
        return false;
    }
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            matrix[row][column] = values[row * 3 + column];
        }
    }
    return true;
}

bool IsIdentityMatrix(const float matrix[3][3]) {
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const float expected = (row == column) ? 1.0f : 0.0f;
            if (std::fabs(matrix[row][column] - expected) > 0.0001f) {
                return false;
            }
        }
    }
    return true;
}

void CopyMatrix(const float source[3][3], float destination[3][3]) {
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            destination[row][column] = source[row][column];
        }
    }
}

void LogMatrix(const char* what, const float matrix[3][3]) {
    ALOGI("sensors: %s matrix [%g %g %g; %g %g %g; %g %g %g]", what,
          matrix[0][0], matrix[0][1], matrix[0][2],
          matrix[1][0], matrix[1][1], matrix[1][2],
          matrix[2][0], matrix[2][1], matrix[2][2]);
}

void Trim(char* s) {
    size_t n = std::strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' ||
                     s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

bool ReadFileAt(int dir_fd, const char* name, char* buf, size_t buf_size) {
    int fd = openat(dir_fd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    ssize_t n = pread(fd, buf, buf_size - 1, 0);
    int saved_errno = errno;
    close(fd);
    if (n <= 0) {
        errno = saved_errno;
        return false;
    }
    buf[n] = '\0';
    Trim(buf);
    return true;
}

}  // namespace

IioSensor::~IioSensor() {
    for (int fd : {x_fd_, y_fd_, z_fd_, value_fd_}) {
        if (fd >= 0) {
            close(fd);
        }
    }
    if (dir_fd_ >= 0) {
        close(dir_fd_);
    }
}

int IioSensor::OpenAttr(const char* name) const {
    int fd = openat(dir_fd_, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGW("sensors: attribute %s not available: %s", name, strerror(errno));
    }
    return fd;
}

bool IioSensor::ReadIntFd(int fd, int64_t* value) const {
    if (fd < 0 || value == nullptr) {
        return false;
    }
    char buf[64];
    ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    char* end = nullptr;
    errno = 0;
    long long parsed = std::strtoll(buf, &end, 10);
    if (errno != 0 || end == buf) {
        return false;
    }
    *value = static_cast<int64_t>(parsed);
    return true;
}

bool IioSensor::ReadFloatAttr(const char* name, float* value) const {
    char buf[64];
    if (!ReadFileAt(dir_fd_, name, buf, sizeof(buf))) {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    float parsed = std::strtof(buf, &end);
    if (errno != 0 || end == buf) {
        return false;
    }
    *value = parsed;
    return true;
}

bool IioSensor::ReadIntAttr(const char* name, int64_t* value) const {
    char buf[64];
    if (!ReadFileAt(dir_fd_, name, buf, sizeof(buf))) {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    long long parsed = std::strtoll(buf, &end, 10);
    if (errno != 0 || end == buf) {
        return false;
    }
    *value = static_cast<int64_t>(parsed);
    return true;
}

bool IioSensor::OpenDevice(const char* name, std::string* error) {
    const char* root = getenv("NIKEL_IIO_ROOT");
    if (root == nullptr || root[0] == '\0') {
        root = kIioRoot;
    }
    for (int index = 0; index < 32; ++index) {
        char path[256];
        std::snprintf(path, sizeof(path), "%s/iio:device%d", root, index);
        int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        char device_name[64];
        if (ReadFileAt(fd, "name", device_name, sizeof(device_name)) &&
            std::strcmp(device_name, name) == 0) {
            dir_fd_ = fd;
            ALOGI("sensors: using %s (%s)", path, device_name);
            return true;
        }
        close(fd);
    }
    if (error != nullptr) {
        *error = std::string("IIO device '") + name + "' not found under " + kIioRoot;
    }
    return false;
}

namespace {

bool ReadScale(int dir_fd, const char* axis_name, const char* global_name, float fallback,
               float* out) {
    char buf[64];
    if (ReadFileAt(dir_fd, axis_name, buf, sizeof(buf))) {
        char* end = nullptr;
        float parsed = std::strtof(buf, &end);
        if (end != buf && parsed != 0.0f) {
            *out = parsed;
            return true;
        }
    }
    if (ReadFileAt(dir_fd, global_name, buf, sizeof(buf))) {
        char* end = nullptr;
        float parsed = std::strtof(buf, &end);
        if (end != buf && parsed != 0.0f) {
            *out = parsed;
            return true;
        }
    }
    *out = fallback;
    return false;
}

}  // namespace

void IioSensor::LoadMountMatrix() {
    const float(*board_matrix)[3] = nullptr;
    const char* sensor_name = nullptr;

    switch (kind_) {
        case IioKind::kAccelerometer:
            sensor_name = "accelerometer";
            board_matrix = kAccelGyroMount;
            break;
        case IioKind::kGyroscope:
            sensor_name = "gyroscope";
            board_matrix = kAccelGyroMount;
            break;
        case IioKind::kMagnetometer:
            sensor_name = "magnetometer";
            board_matrix = kMagnetometerMount;
            break;
        case IioKind::kLight:
        case IioKind::kProximity:
        case IioKind::kTemperature:
            return;
    }
    if (board_matrix == nullptr) {
        return;
    }

    // Prefer a real DT matrix when the kernel has one.  An identity matrix
    // here means the DT has no mount-matrix (the driver logs "using
    // identity"), which is wrong for this board, so fall back to the stock
    // vendor direction values.
    char buffer[256];
    float dt_matrix[3][3];
    if (ReadFileAt(dir_fd_, "in_mount_matrix", buffer, sizeof(buffer)) &&
        ParseMountMatrix(buffer, dt_matrix) && !IsIdentityMatrix(dt_matrix)) {
        CopyMatrix(dt_matrix, mount_);
        ALOGI("sensors: %s using DT mount matrix", sensor_name);
        LogMatrix("DT", mount_);
        return;
    }

    CopyMatrix(board_matrix, mount_);
    ALOGI("sensors: %s using nikel board mount matrix", sensor_name);
    LogMatrix("board", mount_);
}

bool IioSensor::OpenAttributes(std::string* error) {
    auto fail = [&](const char* what) {
        if (error != nullptr) {
            *error = std::string("missing IIO attribute: ") + what;
        }
        return false;
    };

    LoadMountMatrix();

    switch (kind_) {
        case IioKind::kAccelerometer:
            x_fd_ = OpenAttr("in_accel_x_raw");
            y_fd_ = OpenAttr("in_accel_y_raw");
            z_fd_ = OpenAttr("in_accel_z_raw");
            if (x_fd_ < 0) return fail("in_accel_x_raw");
            if (y_fd_ < 0) return fail("in_accel_y_raw");
            if (z_fd_ < 0) return fail("in_accel_z_raw");
            ReadScale(dir_fd_, "in_accel_x_scale", "in_accel_scale", kDefaultAccelScale,
                      &scale_x_);
            ReadScale(dir_fd_, "in_accel_y_scale", "in_accel_scale", scale_x_, &scale_y_);
            ReadScale(dir_fd_, "in_accel_z_scale", "in_accel_scale", scale_y_, &scale_z_);
            return true;

        case IioKind::kGyroscope:
            x_fd_ = OpenAttr("in_anglvel_x_raw");
            y_fd_ = OpenAttr("in_anglvel_y_raw");
            z_fd_ = OpenAttr("in_anglvel_z_raw");
            if (x_fd_ < 0) return fail("in_anglvel_x_raw");
            if (y_fd_ < 0) return fail("in_anglvel_y_raw");
            if (z_fd_ < 0) return fail("in_anglvel_z_raw");
            ReadScale(dir_fd_, "in_anglvel_x_scale", "in_anglvel_scale", kDefaultGyroScale,
                      &scale_x_);
            ReadScale(dir_fd_, "in_anglvel_y_scale", "in_anglvel_scale", scale_x_, &scale_y_);
            ReadScale(dir_fd_, "in_anglvel_z_scale", "in_anglvel_scale", scale_y_, &scale_z_);
            return true;

        case IioKind::kMagnetometer:
            x_fd_ = OpenAttr("in_magn_x_raw");
            y_fd_ = OpenAttr("in_magn_y_raw");
            z_fd_ = OpenAttr("in_magn_z_raw");
            if (x_fd_ < 0) return fail("in_magn_x_raw");
            if (y_fd_ < 0) return fail("in_magn_y_raw");
            if (z_fd_ < 0) return fail("in_magn_z_raw");
            // The IIO scale is in gauss/LSB.  Android reports microtesla, and
            // 1 G == 100 uT, so fold the conversion into the per-axis scales.
            ReadScale(dir_fd_, "in_magn_x_scale", "in_magn_scale", kDefaultMagnScale,
                      &scale_x_);
            ReadScale(dir_fd_, "in_magn_y_scale", "in_magn_scale", scale_x_, &scale_y_);
            ReadScale(dir_fd_, "in_magn_z_scale", "in_magn_scale", scale_y_, &scale_z_);
            scale_x_ *= 100.0f;
            scale_y_ *= 100.0f;
            scale_z_ *= 100.0f;
            return true;

        case IioKind::kLight:
            value_fd_ = OpenAttr("in_illuminance_input");
            if (value_fd_ < 0) {
                value_fd_ = OpenAttr("in_illuminance_raw");
            }
            if (value_fd_ < 0) return fail("in_illuminance_input/in_illuminance_raw");
            ReadScale(dir_fd_, "in_illuminance_scale", "in_illuminance_scale",
                      kDefaultLightScale, &scale_value_);
            return true;

        case IioKind::kProximity:
            value_fd_ = OpenAttr("in_proximity_input");
            if (value_fd_ < 0) {
                value_fd_ = OpenAttr("in_proximity_raw");
            }
            if (value_fd_ < 0) return fail("in_proximity_input/in_proximity_raw");
            if (!ReadIntAttr("in_proximity_threshold", &proximity_threshold_)) {
                proximity_threshold_ = 150;
            }
            ALOGI("sensors: proximity raw threshold %lld (higher == closer)",
                  static_cast<long long>(proximity_threshold_));
            return true;

        case IioKind::kTemperature:
            value_fd_ = OpenAttr("in_temp_input");
            if (value_fd_ < 0) return fail("in_temp_input");
            scale_value_ = kDefaultTempScale;
            return true;
    }
    return fail("unknown sensor kind");
}

std::unique_ptr<IioSensor> IioSensor::Create(IioKind kind, std::string* error) {
    auto sensor = std::unique_ptr<IioSensor>(new IioSensor());
    sensor->kind_ = kind;

    const char* device_name = nullptr;
    switch (kind) {
        case IioKind::kAccelerometer:
        case IioKind::kGyroscope:
            device_name = "bmi160";
            break;
        case IioKind::kMagnetometer:
        case IioKind::kTemperature:
            device_name = "yas537";
            break;
        case IioKind::kLight:
        case IioKind::kProximity:
            device_name = "ltr579";
            break;
    }
    if (device_name == nullptr) {
        if (error != nullptr) *error = "unknown sensor kind";
        return nullptr;
    }
    if (!sensor->OpenDevice(device_name, error)) {
        return nullptr;
    }
    if (!sensor->OpenAttributes(error)) {
        ALOGE("sensors: %s: %s", device_name, error != nullptr ? error->c_str() : "open failed");
        return nullptr;
    }
    return sensor;
}

bool IioSensor::Read(IioReading* reading) {
    if (reading == nullptr) {
        return false;
    }
    *reading = IioReading{};

    auto read_xyz = [&](float sx, float sy, float sz) {
        int64_t x = 0, y = 0, z = 0;
        if (!ReadIntFd(x_fd_, &x) || !ReadIntFd(y_fd_, &y) || !ReadIntFd(z_fd_, &z)) {
            return false;
        }
        const float raw_x = static_cast<float>(x) * sx;
        const float raw_y = static_cast<float>(y) * sy;
        const float raw_z = static_cast<float>(z) * sz;
        reading->x = mount_[0][0] * raw_x + mount_[0][1] * raw_y + mount_[0][2] * raw_z;
        reading->y = mount_[1][0] * raw_x + mount_[1][1] * raw_y + mount_[1][2] * raw_z;
        reading->z = mount_[2][0] * raw_x + mount_[2][1] * raw_y + mount_[2][2] * raw_z;
        reading->valid = true;
        return true;
    };

    switch (kind_) {
        case IioKind::kAccelerometer:
        case IioKind::kGyroscope:
        case IioKind::kMagnetometer:
            return read_xyz(scale_x_, scale_y_, scale_z_);

        case IioKind::kLight: {
            int64_t raw = 0;
            if (!ReadIntFd(value_fd_, &raw)) return false;
            reading->raw_value = raw;
            reading->value = static_cast<float>(raw) * scale_value_;
            reading->valid = true;
            return true;
        }

        case IioKind::kProximity: {
            int64_t raw = 0;
            if (!ReadIntFd(value_fd_, &raw)) return false;
            reading->raw_value = raw;
            reading->value = static_cast<float>(raw);
            reading->valid = true;
            return true;
        }

        case IioKind::kTemperature: {
            int64_t raw = 0;
            if (!ReadIntFd(value_fd_, &raw)) return false;
            reading->raw_value = raw;
            reading->value = static_cast<float>(raw) * scale_value_;
            reading->valid = true;
            return true;
        }
    }
    return false;
}

}  // namespace sensors
}  // namespace nikel
