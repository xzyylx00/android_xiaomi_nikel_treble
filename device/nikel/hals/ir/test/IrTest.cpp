/*
 * nikel consumer IR HAL - AIDL client used for on-device smoke tests.
 *
 * This talks to android.hardware.ir.IConsumerIr/default through
 * servicemanager; it does not touch /dev/irtx directly.  Build with
 * build-ir.sh.
 */
#include <aidl/android/hardware/ir/ConsumerIrFreqRange.h>
#include <aidl/android/hardware/ir/IConsumerIr.h>
#include <android/binder_manager.h>
#include <android/binder_status.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using aidl::android::hardware::ir::ConsumerIrFreqRange;
using aidl::android::hardware::ir::IConsumerIr;

namespace {

constexpr char kServiceName[] = "android.hardware.ir.IConsumerIr/default";

int gFailures;
int gSkips;

void Pass(const char* what) {
    printf("PASS: %s\n", what);
}

void Fail(const char* what) {
    printf("FAIL: %s\n", what);
    gFailures++;
}

void Skip(const char* what) {
    printf("SKIP: %s\n", what);
    gSkips++;
}

std::shared_ptr<IConsumerIr> Connect() {
    AIBinder* raw = AServiceManager_checkService(kServiceName);
    if (raw == nullptr) {
        fprintf(stderr, "service not registered: %s\n", kServiceName);
        return nullptr;
    }
    ndk::SpAIBinder binder(raw);
    auto ir = IConsumerIr::fromBinder(binder);
    if (ir == nullptr) {
        fprintf(stderr, "failed to cast %s to IConsumerIr\n", kServiceName);
    }
    return ir;
}

bool InRange(int32_t hz, const std::vector<ConsumerIrFreqRange>& ranges) {
    for (const auto& range : ranges) {
        if (hz >= range.minHz && hz <= range.maxHz) {
            return true;
        }
    }
    return false;
}

int List(const std::shared_ptr<IConsumerIr>& ir) {
    int32_t version = -1;
    auto versionStatus = ir->getInterfaceVersion(&version);
    if (!versionStatus.isOk()) {
        fprintf(stderr, "getInterfaceVersion failed: %s\n",
                versionStatus.getDescription().c_str());
        return 1;
    }
    printf("service: %s\n", kServiceName);
    printf("interface version: %d (compiled against %d)\n", version, IConsumerIr::version);

    std::vector<ConsumerIrFreqRange> ranges;
    auto status = ir->getCarrierFreqs(&ranges);
    if (!status.isOk()) {
        fprintf(stderr, "getCarrierFreqs failed: %s\n", status.getDescription().c_str());
        return 1;
    }
    printf("carrier ranges: %zu\n", ranges.size());
    for (const auto& range : ranges) {
        printf("  %d..%d Hz\n", range.minHz, range.maxHz);
    }
    return 0;
}

bool ExpectTransmitOk(const std::shared_ptr<IConsumerIr>& ir, int32_t hz,
                      const std::vector<int32_t>& pattern, const char* what) {
    auto status = ir->transmit(hz, pattern);
    if (!status.isOk()) {
        printf("FAIL: %s: %s\n", what, status.getDescription().c_str());
        gFailures++;
        return false;
    }
    Pass(what);
    return true;
}

void ExpectError(const std::shared_ptr<IConsumerIr>& ir, int32_t hz,
                 const std::vector<int32_t>& pattern, binder_exception_t want,
                 const char* what) {
    auto status = ir->transmit(hz, pattern);
    if (status.isOk()) {
        printf("FAIL: %s (call succeeded)\n", what);
        gFailures++;
        return;
    }
    if (status.getExceptionCode() != want) {
        printf("FAIL: %s (exception %d want %d: %s)\n", what,
               static_cast<int>(status.getExceptionCode()), static_cast<int>(want),
               status.getDescription().c_str());
        gFailures++;
        return;
    }
    Pass(what);
}

}  // namespace

int main(int argc, char** argv) {
    bool longTest = false;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--list") == 0) {
            auto ir = Connect();
            return ir == nullptr ? 1 : List(ir);
        } else if (strcmp(argv[i], "--long") == 0) {
            longTest = true;
        } else {
            fprintf(stderr, "usage: %s [--list] [--long]\n", argv[0]);
            return 2;
        }
    }

    auto ir = Connect();
    if (ir == nullptr) {
        return 1;
    }

    if (List(ir) != 0) {
        return 1;
    }

    std::vector<ConsumerIrFreqRange> ranges;
    auto rangeStatus = ir->getCarrierFreqs(&ranges);
    if (!rangeStatus.isOk() || ranges.empty()) {
        Fail("getCarrierFreqs returned no ranges");
    } else if (!InRange(38000, ranges)) {
        Fail("38 kHz not covered by getCarrierFreqs");
    } else {
        Pass("38 kHz covered by getCarrierFreqs");
    }

    // NEC frame: 9 ms mark, 4.5 ms space, 32 bits.  AIDL passes microseconds.
    std::vector<int32_t> nec = {9000, 4500};
    for (int i = 0; i < 32; ++i) {
        nec.push_back(560);
        nec.push_back((i & 1) ? 1690 : 560);
    }
    ExpectTransmitOk(ir, 38000, nec, "transmit NEC frame @38 kHz");

    // Odd pattern: the HAL appends a zero-length space and the driver still
    // turns the carrier off at the end.
    std::vector<int32_t> odd = {9000, 4500, 560};
    ExpectTransmitOk(ir, 38000, odd, "transmit odd-length pattern");

    // Rejected before reaching the driver.
    ExpectError(ir, 100000, nec, EX_UNSUPPORTED_OPERATION,
                "unsupported carrier 100 kHz");
    ExpectError(ir, 38000, {}, EX_ILLEGAL_ARGUMENT, "empty pattern");
    ExpectError(ir, 38000, std::vector<int32_t>(1025, 10), EX_ILLEGAL_ARGUMENT,
                "1025-entry pattern");
    ExpectError(ir, 38000, {1000000, 2000000}, EX_ILLEGAL_ARGUMENT,
                "pattern longer than 2 s");

    if (longTest) {
        // 400 ms mark + 400 ms space exercises the carrier and the long-space
        // sleep path; the driver's sysfs stats can then be inspected.
        std::vector<int32_t> pattern = {400000, 400000};
        ExpectTransmitOk(ir, 38000, pattern, "transmit 400 ms mark+space");
    } else {
        Skip("long 400 ms mark+space (use --long)");
    }

    printf("RESULT: %s (%d failures, %d skips)\n", gFailures ? "FAIL" : "PASS",
           gFailures, gSkips);
    return gFailures ? 1 : 0;
}
