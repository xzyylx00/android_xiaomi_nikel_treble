/*
 * Copyright (C) 2026 The nikel-gki project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Sensors.h"

#include <log/log.h>

#include <chrono>
#include <cmath>
#include <ctime>
#include <vector>

#include <android/binder_ibinder.h>

using ::ndk::ScopedAStatus;

namespace aidl {
namespace android {
namespace hardware {
namespace sensors {
namespace {

constexpr int64_t kMsToNs = 1'000'000LL;
constexpr int64_t kDefaultOnChangePeriodNs = 100 * kMsToNs;
constexpr int64_t kIdleWakeNs = 100 * kMsToNs;

SensorInfo MakeSensorInfo(int32_t handle, SensorType type, const char* name, const char* vendor,
                          float max_range, float resolution, float power, int32_t min_delay_us,
                          int32_t max_delay_us, int32_t flags) {
    SensorInfo info;
    info.sensorHandle = handle;
    info.name = name;
    info.vendor = vendor;
    info.version = 1;
    info.type = type;
    info.typeAsString = "";
    info.maxRange = max_range;
    info.resolution = resolution;
    info.power = power;
    info.minDelayUs = min_delay_us;
    info.fifoReservedEventCount = 0;
    info.fifoMaxEventCount = 0;
    info.requiredPermission = "";
    info.maxDelayUs = max_delay_us;
    info.flags = flags;
    return info;
}

}  // namespace

Sensors::Sensors()
    : death_recipient_(AIBinder_DeathRecipient_new(&Sensors::OnCallbackBinderDied)) {
    // BMI160 accelerometer (IIO device 0).
    AddSensor(1,
              MakeSensorInfo(1, SensorType::ACCELEROMETER, "BMI160 Accelerometer",
                             "Bosch Sensortec", 39.2266f /* +/-4 g */, 0.000598f, 0.5f, 5000,
                             1000000, SensorInfo::SENSOR_FLAG_BITS_CONTINUOUS_MODE),
              nikel::sensors::IioKind::kAccelerometer, 5 * kMsToNs);

    // YAS537 magnetometer (IIO device 1).  Android wants microtesla.
    AddSensor(2,
              MakeSensorInfo(2, SensorType::MAGNETIC_FIELD, "YAS537 Magnetometer", "Yamaha",
                             490.0f /* +/-4.9 G */, 0.001f, 0.1f, 20000, 1000000,
                             SensorInfo::SENSOR_FLAG_BITS_CONTINUOUS_MODE),
              nikel::sensors::IioKind::kMagnetometer, 20 * kMsToNs);

    // BMI160 gyroscope (IIO device 0).
    AddSensor(3,
              MakeSensorInfo(3, SensorType::GYROSCOPE, "BMI160 Gyroscope", "Bosch Sensortec",
                             34.9066f /* +/-2000 dps */, 0.001065f, 0.5f, 5000, 1000000,
                             SensorInfo::SENSOR_FLAG_BITS_CONTINUOUS_MODE),
              nikel::sensors::IioKind::kGyroscope, 5 * kMsToNs);

    // LTR579 ambient light (IIO device 2).
    AddSensor(4,
              MakeSensorInfo(4, SensorType::LIGHT, "LTR579 Ambient Light", "Lite-On", 65535.0f,
                             1.0f, 0.1f, 100000, 1000000,
                             SensorInfo::SENSOR_FLAG_BITS_CONTINUOUS_MODE),
              nikel::sensors::IioKind::kLight, 100 * kMsToNs);

    // LTR579 proximity (IIO device 2).  Reported as near (0 cm) / far (maxRange).
    AddSensor(5,
              MakeSensorInfo(5, SensorType::PROXIMITY, "LTR579 Proximity", "Lite-On", 10.0f,
                             1.0f, 0.1f, 0, 0,
                             SensorInfo::SENSOR_FLAG_BITS_ON_CHANGE_MODE),
              nikel::sensors::IioKind::kProximity, kDefaultOnChangePeriodNs);

    // YAS537 temperature (IIO device 1), optional.
    AddSensor(6,
              MakeSensorInfo(6, SensorType::AMBIENT_TEMPERATURE, "YAS537 Temperature", "Yamaha",
                             85.0f, 0.1f, 0.1f, 0, 0,
                             SensorInfo::SENSOR_FLAG_BITS_ON_CHANGE_MODE),
              nikel::sensors::IioKind::kTemperature, 1000 * kMsToNs);
}

Sensors::~Sensors() {
    StopPollThread();

    {
        std::lock_guard<std::mutex> guard(queue_lock_);
        if (event_flag_ != nullptr) {
            ::android::hardware::EventFlag::deleteEventFlag(&event_flag_);
            event_flag_ = nullptr;
        }
        event_queue_.reset();
        wake_lock_queue_.reset();
    }

    {
        std::lock_guard<std::mutex> guard(lock_);
        if (callback_ != nullptr) {
            AIBinder_unlinkToDeath(callback_->asBinder().get(), death_recipient_.get(), this);
            callback_.reset();
        }
    }
}

void Sensors::AddSensor(int32_t handle, const SensorInfo& info, nikel::sensors::IioKind kind,
                        int64_t default_period_ns) {
    std::string error;
    auto iio = nikel::sensors::IioSensor::Create(kind, &error);
    if (!iio) {
        ALOGE("sensors: not registering handle %d (%s): %s", handle, info.name.c_str(),
              error.c_str());
        return;
    }

    SensorState state;
    state.info = info;
    state.kind = kind;
    state.iio = std::move(iio);
    state.period_ns = default_period_ns;
    if (!IsOnChange(info)) {
        const int64_t min_ns = static_cast<int64_t>(info.minDelayUs) * 1000LL;
        if (state.period_ns < min_ns) {
            state.period_ns = min_ns;
        }
    }

    sensors_.emplace(handle, std::move(state));
    ALOGI("sensors: registered handle=%d type=%d name=%s", handle,
          static_cast<int32_t>(info.type), info.name.c_str());
}

ScopedAStatus Sensors::activate(int32_t sensorHandle, bool enabled) {
    std::lock_guard<std::mutex> guard(lock_);
    auto it = sensors_.find(sensorHandle);
    if (it == sensors_.end()) {
        return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    SensorState& state = it->second;
    if (enabled) {
        if (!state.active) {
            state.active = true;
            state.next_ns = 0;
            state.have_last = false;
        }
    } else {
        state.active = false;
        state.next_ns = 0;
        state.have_last = false;
    }
    ALOGI("sensors: handle=%d %s", sensorHandle, enabled ? "activated" : "deactivated");
    wake_cv_.notify_all();
    return ScopedAStatus::ok();
}

ScopedAStatus Sensors::batch(int32_t sensorHandle, int64_t samplingPeriodNs,
                             int64_t maxReportLatencyNs) {
    std::lock_guard<std::mutex> guard(lock_);
    auto it = sensors_.find(sensorHandle);
    if (it == sensors_.end()) {
        return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    if (samplingPeriodNs < 0) {
        return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    SensorState& state = it->second;
    if (!IsOnChange(state.info)) {
        int64_t period = samplingPeriodNs;
        const int64_t min_ns = static_cast<int64_t>(state.info.minDelayUs) * 1000LL;
        const int64_t max_ns = state.info.maxDelayUs > 0
                                       ? static_cast<int64_t>(state.info.maxDelayUs) * 1000LL
                                       : min_ns;
        if (period < min_ns) period = min_ns;
        if (max_ns > 0 && period > max_ns) period = max_ns;
        if (period <= 0) period = min_ns;
        state.period_ns = period;
        if (state.active) {
            state.next_ns = 0;
        }
    }
    ALOGI("sensors: batch handle=%d period=%lldns latency=%lldns (applied %lldns)", sensorHandle,
          static_cast<long long>(samplingPeriodNs), static_cast<long long>(maxReportLatencyNs),
          static_cast<long long>(state.period_ns));
    wake_cv_.notify_all();
    return ScopedAStatus::ok();
}

ScopedAStatus Sensors::flush(int32_t sensorHandle) {
    std::lock_guard<std::mutex> guard(lock_);
    auto it = sensors_.find(sensorHandle);
    if (it == sensors_.end()) {
        return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    if (!it->second.active) {
        return ScopedAStatus::fromServiceSpecificError(ISensors::ERROR_BAD_VALUE);
    }

    Event event;
    event.timestamp = NowNs();
    event.sensorHandle = sensorHandle;
    event.sensorType = SensorType::META_DATA;
    Event::EventPayload::MetaData meta;
    meta.what = Event::EventPayload::MetaData::MetaDataEventType::META_DATA_FLUSH_COMPLETE;
    event.payload.set<Event::EventPayload::Tag::meta>(meta);
    PostEvent(event);
    return ScopedAStatus::ok();
}

ScopedAStatus Sensors::getSensorsList(std::vector<SensorInfo>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    std::lock_guard<std::mutex> guard(lock_);
    _aidl_return->clear();
    _aidl_return->reserve(sensors_.size());
    for (const auto& entry : sensors_) {
        _aidl_return->push_back(entry.second.info);
    }
    return ScopedAStatus::ok();
}

ScopedAStatus Sensors::initialize(
        const ::aidl::android::hardware::common::fmq::MQDescriptor<
                Event, ::aidl::android::hardware::common::fmq::SynchronizedReadWrite>&
                eventQueueDescriptor,
        const ::aidl::android::hardware::common::fmq::MQDescriptor<
                int32_t, ::aidl::android::hardware::common::fmq::SynchronizedReadWrite>&
                wakeLockDescriptor,
        const std::shared_ptr<ISensorsCallback>& sensorsCallback) {
    if (sensorsCallback == nullptr) {
        ALOGE("sensors: initialize with null callback");
        return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    StopPollThread();

    {
        std::lock_guard<std::mutex> guard(queue_lock_);
        if (event_flag_ != nullptr) {
            ::android::hardware::EventFlag::deleteEventFlag(&event_flag_);
            event_flag_ = nullptr;
        }
        event_queue_.reset();
        wake_lock_queue_.reset();

        auto queue = std::make_unique<EventQueue>(eventQueueDescriptor, true /* resetPointers */);
        if (!queue->isValid() || queue->getQuantumSize() != sizeof(Event)) {
            ALOGE("sensors: invalid Event FMQ (valid=%d quantum=%zu expected=%zu)",
                  queue->isValid() ? 1 : 0, queue->getQuantumSize(), sizeof(Event));
            return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        auto wake_queue = std::make_unique<WakeLockQueue>(wakeLockDescriptor,
                                                          true /* resetPointers */);
        if (!wake_queue->isValid() || wake_queue->getQuantumSize() != sizeof(int32_t)) {
            ALOGE("sensors: invalid Wake Lock FMQ (valid=%d quantum=%zu)", wake_queue->isValid(),
                  wake_queue->getQuantumSize());
            return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        if (::android::hardware::EventFlag::createEventFlag(queue->getEventFlagWord(),
                                                            &event_flag_) != 0) {
            ALOGE("sensors: failed to create EventFlag");
            event_flag_ = nullptr;
            return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        event_queue_ = std::move(queue);
        wake_lock_queue_ = std::move(wake_queue);
        ALOGI("sensors: initialized Event FMQ (quantum=%zu, capacity=%zu events)",
              event_queue_->getQuantumSize(), event_queue_->getQuantumCount());
    }

    {
        std::lock_guard<std::mutex> guard(lock_);
        for (auto& entry : sensors_) {
            entry.second.active = false;
            entry.second.next_ns = 0;
            entry.second.have_last = false;
        }
        running_ = true;

        if (callback_ != nullptr) {
            AIBinder_unlinkToDeath(callback_->asBinder().get(), death_recipient_.get(), this);
        }
        callback_ = sensorsCallback;
        binder_status_t status =
                AIBinder_linkToDeath(callback_->asBinder().get(), death_recipient_.get(), this);
        if (status != STATUS_OK) {
            ALOGW("sensors: AIBinder_linkToDeath failed: %d", status);
        }
    }

    poll_thread_ = std::thread(&Sensors::PollLoop, this);
    return ScopedAStatus::ok();
}

ScopedAStatus Sensors::injectSensorData(const Event& /* event */) {
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ScopedAStatus Sensors::configDirectReport(int32_t /* sensorHandle */, int32_t /* channelHandle */,
                                          ISensors::RateLevel /* rate */,
                                          int32_t* _aidl_return) {
    if (_aidl_return != nullptr) {
        *_aidl_return = 0;
    }
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ScopedAStatus Sensors::registerDirectChannel(const ISensors::SharedMemInfo& /* mem */,
                                             int32_t* _aidl_return) {
    if (_aidl_return != nullptr) {
        *_aidl_return = 0;
    }
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ScopedAStatus Sensors::unregisterDirectChannel(int32_t /* channelHandle */) {
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ScopedAStatus Sensors::setOperationMode(ISensors::OperationMode mode) {
    if (mode == ISensors::OperationMode::NORMAL) {
        return ScopedAStatus::ok();
    }
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

void Sensors::StopPollThread() {
    {
        std::lock_guard<std::mutex> guard(lock_);
        running_ = false;
    }
    wake_cv_.notify_all();
    if (poll_thread_.joinable()) {
        poll_thread_.join();
    }
}

void Sensors::PollLoop() {
    std::unique_lock<std::mutex> guard(lock_);

    while (running_) {
        const int64_t now = NowNs();
        int64_t next_deadline = now + kIdleWakeNs;
        std::vector<Event> events;

        for (auto& entry : sensors_) {
            SensorState& state = entry.second;
            if (!state.active) {
                continue;
            }

            const bool on_change = IsOnChange(state.info);
            int64_t period = on_change ? kDefaultOnChangePeriodNs : state.period_ns;
            if (period <= 0) {
                period = kDefaultOnChangePeriodNs;
            }

            if (state.next_ns == 0) {
                state.next_ns = now;
            }
            if (state.next_ns > now + 200'000LL) {  // 0.2 ms early-wake tolerance
                if (state.next_ns < next_deadline) {
                    next_deadline = state.next_ns;
                }
                continue;
            }

            nikel::sensors::IioReading reading;
            if (!state.iio || !state.iio->Read(&reading) || !reading.valid) {
                state.next_ns = now + period;
                if (state.next_ns < next_deadline) {
                    next_deadline = state.next_ns;
                }
                continue;
            }

            Event event;
            float value = 0.0f;
            if (BuildEvent(state, reading, now, &event, &value)) {
                bool emit = true;
                if (on_change && state.have_last) {
                    const float epsilon =
                            state.kind == nikel::sensors::IioKind::kProximity ? 0.5f : 0.05f;
                    if (std::fabs(value - state.last_value) < epsilon) {
                        emit = false;
                    }
                }
                if (emit) {
                    events.push_back(event);
                    state.last_value = value;
                    state.have_last = true;
                }
            }

            state.next_ns = (state.next_ns > now) ? state.next_ns + period : now + period;
            if (state.next_ns < next_deadline) {
                next_deadline = state.next_ns;
            }
        }

        guard.unlock();
        for (const Event& event : events) {
            PostEvent(event);
        }
        guard.lock();

        if (!running_) {
            break;
        }

        int64_t wait_ns = next_deadline - NowNs();
        if (wait_ns < 0) {
            wait_ns = 0;
        }
        if (wait_ns > kIdleWakeNs) {
            wait_ns = kIdleWakeNs;
        }
        wake_cv_.wait_for(guard, std::chrono::nanoseconds(wait_ns));
    }
}

bool Sensors::BuildEvent(const SensorState& state, const nikel::sensors::IioReading& reading,
                         int64_t timestamp_ns, Event* event, float* value_out) const {
    if (event == nullptr || value_out == nullptr) {
        return false;
    }

    Event out;
    out.timestamp = timestamp_ns;
    out.sensorHandle = state.info.sensorHandle;
    out.sensorType = state.info.type;
    *value_out = 0.0f;

    switch (state.kind) {
        case nikel::sensors::IioKind::kAccelerometer:
        case nikel::sensors::IioKind::kGyroscope:
        case nikel::sensors::IioKind::kMagnetometer: {
            Event::EventPayload::Vec3 vec;
            vec.x = reading.x;
            vec.y = reading.y;
            vec.z = reading.z;
            vec.status = SensorStatus::ACCURACY_HIGH;
            out.payload.set<Event::EventPayload::Tag::vec3>(vec);
            break;
        }

        case nikel::sensors::IioKind::kLight:
            out.payload.set<Event::EventPayload::Tag::scalar>(reading.value);
            *value_out = reading.value;
            break;

        case nikel::sensors::IioKind::kProximity: {
            const bool near = state.iio != nullptr &&
                              reading.raw_value >= state.iio->proximity_threshold();
            const float distance = near ? 0.0f : state.info.maxRange;
            out.payload.set<Event::EventPayload::Tag::scalar>(distance);
            *value_out = distance;
            break;
        }

        case nikel::sensors::IioKind::kTemperature:
            out.payload.set<Event::EventPayload::Tag::scalar>(reading.value);
            *value_out = reading.value;
            break;
    }

    *event = out;
    return true;
}

bool Sensors::IsOnChange(const SensorInfo& info) {
    const int32_t mode = info.flags & SensorInfo::SENSOR_FLAG_BITS_MASK_REPORTING_MODE;
    return mode == SensorInfo::SENSOR_FLAG_BITS_ON_CHANGE_MODE;
}

int64_t Sensors::NowNs() {
    struct timespec ts {};
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000LL + ts.tv_nsec;
}

void Sensors::PostEvent(const Event& event) {
    std::lock_guard<std::mutex> guard(queue_lock_);
    if (!event_queue_ || event_queue_->getQuantumSize() != sizeof(Event)) {
        return;
    }
    if (!event_queue_->write(&event, 1)) {
        // Dropping is preferable to blocking the sensor thread on a full queue.
        if ((dropped_events_++ % 200) == 0) {
            ALOGW("sensors: Event FMQ full, dropping events (total=%llu)",
                  static_cast<unsigned long long>(dropped_events_));
        }
        return;
    }
    if (event_flag_ != nullptr) {
        event_flag_->wake(
                static_cast<uint32_t>(ISensors::EVENT_QUEUE_FLAG_BITS_READ_AND_PROCESS));
    }
}

void Sensors::OnCallbackBinderDied(void* cookie) {
    Sensors* self = static_cast<Sensors*>(cookie);
    if (self == nullptr) {
        return;
    }
    // Do NOT stop the poll thread here.  When the HAL process is restarted,
    // sensorservice creates a new callback and calls initialize() again; a
    // death notification from the previous callback can arrive just after the
    // new poll thread starts.  Stopping on that stale notification leaves the
    // process alive with no poll thread (binder-only), so sensorservice keeps
    // the accelerometer "active" but never receives another sample and the
    // display rotation freezes.  The next initialize() resets the FMQ and
    // restarts polling; until then PostEvent simply drops into the old queue.
    ALOGE("sensors: ISensorsCallback binder died; keeping poll thread for reconnect");
}

}  // namespace sensors
}  // namespace hardware
}  // namespace android
}  // namespace aidl
