#ifndef OBD2_CAN_CORE_LIMITS_H
#define OBD2_CAN_CORE_LIMITS_H

#ifdef __cplusplus
#include <cstdint>
enum class C6TimingLimit : std::uint16_t {
#else
enum C6TimingLimit {
#endif

    kObd2C6BrpMin = 2,
    kObd2C6BrpMax = 32768,
    kObd2C6BrpStep = 2,
    kObd2C6Tseg1Max = 16,
    kObd2C6Tseg2Max = 8,
    kObd2C6SjwMax = 4
};

#endif
