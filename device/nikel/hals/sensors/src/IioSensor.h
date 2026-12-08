/*
 * Copyright (C) 2026 The nikel-gki project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace nikel {
namespace sensors {

// Android sensor types that this HAL knows how to read from IIO.
enum class IioKind {
    kAccelerometer,
    kGyroscope,
    kMagnetometer,
    kLight,
    kProximity,
    kTemperature,
};

struct IioReading {
    // Accelerometer (m/s^2), gyroscope (rad/s), magnetometer (uT).
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    // Light (lux), proximity (raw counts), temperature (degrees C).
    float value = 0.0f;

    // Raw proximity counts, kept for threshold decisions / diagnostics.
    int64_t raw_value = 0;

    bool valid = false;
};

// Reads one IIO device through sysfs.  The kernel exposes the raw attributes
// as root:root 0644, so no /dev/iio:device* access and no IIO buffer/trigger
// setup is needed; the HAL only polls the sysfs attributes.
class IioSensor {
  public:
    ~IioSensor();

    static std::unique_ptr<IioSensor> Create(IioKind kind, std::string* error);

    IioKind kind() const { return kind_; }

    bool Read(IioReading* reading);

    // Raw-count threshold used to turn the LTR579 PS count into an Android
    // proximity distance.  Higher counts mean "closer" for the LTR579.
    int64_t proximity_threshold() const { return proximity_threshold_; }

  private:
    IioSensor() = default;
    IioSensor(const IioSensor&) = delete;
    IioSensor& operator=(const IioSensor&) = delete;

    bool OpenDevice(const char* name, std::string* error);
    bool OpenAttributes(std::string* error);
    void LoadMountMatrix();
    int OpenAttr(const char* name) const;
    bool ReadIntFd(int fd, int64_t* value) const;
    bool ReadFloatAttr(const char* name, float* value) const;
    bool ReadIntAttr(const char* name, int64_t* value) const;

    IioKind kind_ = IioKind::kAccelerometer;
    int dir_fd_ = -1;

    int x_fd_ = -1;
    int y_fd_ = -1;
    int z_fd_ = -1;
    int value_fd_ = -1;

    float scale_x_ = 1.0f;
    float scale_y_ = 1.0f;
    float scale_z_ = 1.0f;
    float scale_value_ = 1.0f;

    // Sensor-to-Android coordinate mapping (row-major).  The kernel only
    // exposes the DT mount matrix through sysfs; it does not apply it to the
    // raw attributes, so the HAL must do the rotation itself.
    float mount_[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};

    int64_t proximity_threshold_ = 150;
};

}  // namespace sensors
}  // namespace nikel
