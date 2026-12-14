/*
 * Host-side test for the IIO sysfs reader and unit conversions.
 * It builds a fake /sys/bus/iio/devices tree under a temporary directory and
 * points NIKEL_IIO_ROOT at it.  No Android device or kernel driver is needed.
 */

#include "IioSensor.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void Write(const fs::path& path, const char* value) {
    std::ofstream out(path);
    out << value << "\n";
}

bool Near(float actual, float expected, float epsilon = 0.002f) {
    return std::fabs(actual - expected) <= epsilon;
}

void Check(const char* what, bool ok, float actual = 0.0f, float expected = 0.0f) {
    if (ok) {
        std::printf("PASS %s\n", what);
    } else {
        std::printf("FAIL %s (actual=%g expected=%g)\n", what, actual, expected);
        ++failures;
    }
}

void MakeTree(const fs::path& root) {
    fs::create_directories(root / "iio:device0");
    fs::create_directories(root / "iio:device1");
    fs::create_directories(root / "iio:device2");

    Write(root / "iio:device0/name", "bmi160");
    Write(root / "iio:device0/in_accel_x_raw", "-741");
    Write(root / "iio:device0/in_accel_y_raw", "401");
    Write(root / "iio:device0/in_accel_z_raw", "17104");
    Write(root / "iio:device0/in_accel_scale", "0.000598");
    Write(root / "iio:device0/in_anglvel_x_raw", "-7");
    Write(root / "iio:device0/in_anglvel_y_raw", "-12");
    Write(root / "iio:device0/in_anglvel_z_raw", "5");
    Write(root / "iio:device0/in_anglvel_scale", "0.001065");
    // Identity, as the current DT exposes it (no mount-matrix property).
    Write(root / "iio:device0/in_mount_matrix", "1, 0, 0; 0, 1, 0; 0, 0, 1");

    Write(root / "iio:device1/name", "yas537");
    Write(root / "iio:device1/in_magn_x_raw", "-8700");
    Write(root / "iio:device1/in_magn_y_raw", "-29444");
    Write(root / "iio:device1/in_magn_z_raw", "-136800");
    Write(root / "iio:device1/in_magn_x_scale", "0.00001");
    Write(root / "iio:device1/in_magn_y_scale", "0.00001");
    Write(root / "iio:device1/in_magn_z_scale", "0.00001");
    Write(root / "iio:device1/in_temp_input", "23200");
    Write(root / "iio:device1/in_mount_matrix", "1, 0, 0; 0, 1, 0; 0, 0, 1");

    Write(root / "iio:device2/name", "ltr579");
    Write(root / "iio:device2/in_illuminance_raw", "4");
    Write(root / "iio:device2/in_proximity_raw", "75");
}

}  // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "nikel-iio-test";
    fs::remove_all(root);
    MakeTree(root);
    setenv("NIKEL_IIO_ROOT", root.c_str(), 1);

    std::string error;

    auto accel = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kAccelerometer, &error);
    if (!accel) {
        std::printf("FAIL accel create: %s\n", error.c_str());
        return 1;
    }
    nikel::sensors::IioReading reading;
    Check("accel read", accel->Read(&reading));
    // nikel board mount: Android = (raw_y, -raw_x, raw_z).
    Check("accel x", Near(reading.x, 0.2398f), reading.x, 0.2398f);
    Check("accel y", Near(reading.y, 0.4431f), reading.y, 0.4431f);
    Check("accel z", Near(reading.z, 10.228f, 0.01f), reading.z, 10.228f);

    auto gyro = nikel::sensors::IioSensor::Create(nikel::sensors::IioKind::kGyroscope,
                                                  &error);
    Check("gyro create", gyro != nullptr);
    if (gyro) {
        Check("gyro read", gyro->Read(&reading));
        Check("gyro x", Near(reading.x, -0.01278f), reading.x, -0.01278f);
        Check("gyro y", Near(reading.y, 0.007455f), reading.y, 0.007455f);
        Check("gyro z", Near(reading.z, 0.005325f), reading.z, 0.005325f);
    }

    auto magn = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kMagnetometer, &error);
    Check("magn create", magn != nullptr);
    if (magn) {
        Check("magn read", magn->Read(&reading));
        // nikel mag mount: Android = (-raw_x, -raw_y, raw_z).
        Check("magn x", Near(reading.x, 8.7f, 0.01f), reading.x, 8.7f);
        Check("magn y", Near(reading.y, 29.444f, 0.01f), reading.y, 29.444f);
        Check("magn z", Near(reading.z, -136.8f, 0.05f), reading.z, -136.8f);
    }

    // A non-identity DT matrix must override the board default.  Use a 180
    // degree Z rotation and check that it wins over the built-in accel map.
    Write(root / "iio:device0/in_mount_matrix", "-1, 0, 0; 0, -1, 0; 0, 0, 1");
    auto accel_dt = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kAccelerometer, &error);
    Check("accel dt create", accel_dt != nullptr);
    if (accel_dt) {
        Check("accel dt read", accel_dt->Read(&reading));
        Check("accel dt x", Near(reading.x, 0.4431f), reading.x, 0.4431f);
        Check("accel dt y", Near(reading.y, -0.2398f), reading.y, -0.2398f);
        Check("accel dt z", Near(reading.z, 10.228f, 0.01f), reading.z, 10.228f);
    }

    // Portrait gravity in chip coordinates: the stock direction=3 mount has the
    // chip +X axis pointing at the bottom of the phone, so a portrait phone
    // gives raw (-1g, 0, 0) and Android must report gravity on +Y.
    Write(root / "iio:device0/in_mount_matrix", "1, 0, 0; 0, 1, 0; 0, 0, 1");
    Write(root / "iio:device0/in_accel_x_raw", "-16388");
    Write(root / "iio:device0/in_accel_y_raw", "0");
    Write(root / "iio:device0/in_accel_z_raw", "0");
    auto portrait = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kAccelerometer, &error);
    Check("portrait create", portrait != nullptr);
    if (portrait) {
        Check("portrait read", portrait->Read(&reading));
        Check("portrait x", Near(reading.x, 0.0f, 0.01f), reading.x, 0.0f);
        Check("portrait y", Near(reading.y, 9.8f, 0.01f), reading.y, 9.8f);
        Check("portrait z", Near(reading.z, 0.0f, 0.01f), reading.z, 0.0f);
    }

    // Landscape (left edge down) gives raw chip +Y; Android reports gravity
    // on +X.  The opposite landscape gives raw chip -Y and Android -X.
    Write(root / "iio:device0/in_accel_x_raw", "0");
    Write(root / "iio:device0/in_accel_y_raw", "16388");
    auto landscape = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kAccelerometer, &error);
    Check("landscape create", landscape != nullptr);
    if (landscape) {
        Check("landscape read", landscape->Read(&reading));
        Check("landscape x", Near(reading.x, 9.8f, 0.01f), reading.x, 9.8f);
        Check("landscape y", Near(reading.y, 0.0f, 0.01f), reading.y, 0.0f);
        Check("landscape z", Near(reading.z, 0.0f, 0.01f), reading.z, 0.0f);
    }

    Write(root / "iio:device0/in_accel_y_raw", "-16388");
    auto landscape_reverse = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kAccelerometer, &error);
    Check("landscape reverse create", landscape_reverse != nullptr);
    if (landscape_reverse) {
        Check("landscape reverse read", landscape_reverse->Read(&reading));
        Check("landscape reverse x", Near(reading.x, -9.8f, 0.01f), reading.x, -9.8f);
        Check("landscape reverse y", Near(reading.y, 0.0f, 0.01f), reading.y, 0.0f);
        Check("landscape reverse z", Near(reading.z, 0.0f, 0.01f), reading.z, 0.0f);
    }


    auto light = nikel::sensors::IioSensor::Create(nikel::sensors::IioKind::kLight,
                                                   &error);
    Check("light create", light != nullptr);
    if (light) {
        Check("light read", light->Read(&reading));
        Check("light value", Near(reading.value, 4.0f), reading.value, 4.0f);
    }

    auto prox = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kProximity, &error);
    Check("prox create", prox != nullptr);
    if (prox) {
        Check("prox read", prox->Read(&reading));
        Check("prox raw", reading.raw_value == 75, static_cast<float>(reading.raw_value),
              75.0f);
        Check("prox threshold", prox->proximity_threshold() == 150,
              static_cast<float>(prox->proximity_threshold()), 150.0f);
    }

    auto temp = nikel::sensors::IioSensor::Create(
            nikel::sensors::IioKind::kTemperature, &error);
    Check("temp create", temp != nullptr);
    if (temp) {
        Check("temp read", temp->Read(&reading));
        Check("temp value", Near(reading.value, 23.2f, 0.01f), reading.value, 23.2f);
    }

    fs::remove_all(root);
    std::printf("%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
