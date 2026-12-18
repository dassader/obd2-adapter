#ifndef OBD2_CAN_CORE_BUS_HPP
#define OBD2_CAN_CORE_BUS_HPP

#include "can_core/cancellation.hpp"
#include "can_core/timing.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::can {
inline constexpr unsigned kCan2Bus = 2;
inline constexpr std::size_t kMaximumDataLength = 8;
inline constexpr std::uint32_t kStandardIdMask = 0x7FF;
inline constexpr std::uint32_t kExtendedIdMask = 0x1FFFFFFF;

struct Frame {
    std::uint32_t id{};
    std::array<std::uint8_t, kMaximumDataLength> data{};
    std::uint8_t dlc{};
    bool extended{false};
    bool remote{false};
    std::uint64_t received_us{};
};

inline bool valid_frame(const Frame& frame) {
    return frame.id <= (frame.extended ? kExtendedIdMask : kStandardIdMask) &&
           frame.dlc <= kMaximumDataLength;
}

enum class BusResult : std::uint8_t {
    kOk,
    kTimeout,

    kConfirmationTimeout,
    kCancelled,
    kClosed,
    kBusOff,
    kOverflow,

    kReceiveError,
    kInvalid,
    kFailure,

    kBusy
};

struct Route {
    std::uint32_t id{};
    bool extended{false};
};
[[nodiscard]] inline bool operator==(const Route& left, const Route& right) {
    return left.id == right.id && left.extended == right.extended;
}

enum class ReceiveIdWidth : std::uint8_t { kBoth, kStandard, kExtended };

[[nodiscard]] inline bool receive_id_allows(ReceiveIdWidth width, bool extended) {
    return width == ReceiveIdWidth::kBoth || (width == ReceiveIdWidth::kStandard && !extended) ||
           (width == ReceiveIdWidth::kExtended && extended);
}

struct AcceptanceFilter {
    std::uint32_t pattern{};
    std::uint32_t mask{};
};

[[nodiscard]] inline bool valid_acceptance(const AcceptanceFilter& filter) {
    return filter.pattern <= kExtendedIdMask && filter.mask <= kExtendedIdMask;
}

[[nodiscard]] inline bool acceptance_requires_extended(const AcceptanceFilter& filter) {
    return ((filter.pattern & filter.mask) & ~kStandardIdMask) != 0;
}

struct BusOptions {
    Timing timing;
    bool listen_only{false};

    std::optional<AcceptanceFilter> acceptance{std::nullopt};

    ReceiveIdWidth receive_id_width{ReceiveIdWidth::kBoth};
};

struct HardwareFilterPlan {
    std::uint32_t id{};
    std::uint32_t mask{};
    bool extended{false};
    bool isr_acceptance_enabled{false};
};

[[nodiscard]] inline HardwareFilterPlan plan_hardware_filter(const BusOptions& options) {
    if (!options.acceptance) {

        return HardwareFilterPlan{};
    }
    const auto kRule = *options.acceptance;
    switch (options.receive_id_width) {
    case ReceiveIdWidth::kStandard:

        return HardwareFilterPlan{.id = kRule.pattern & kStandardIdMask,
                                  .mask = kRule.mask & kStandardIdMask,
                                  .extended = false,
                                  .isr_acceptance_enabled = true};
    case ReceiveIdWidth::kExtended:
        return HardwareFilterPlan{.id = kRule.pattern,
                                  .mask = kRule.mask,
                                  .extended = true,
                                  .isr_acceptance_enabled = true};
    case ReceiveIdWidth::kBoth:
    default:
        if (acceptance_requires_extended(kRule)) {
            return HardwareFilterPlan{.id = kRule.pattern,
                                      .mask = kRule.mask,
                                      .extended = true,
                                      .isr_acceptance_enabled = false};
        }
        return HardwareFilterPlan{.isr_acceptance_enabled = true};
    }
}

// Per-controller counters outlive individual sessions and protocol resets.
struct BusCounters {
    std::uint32_t received{};
    std::uint32_t transmitted{};
    std::uint32_t ack_errors{};
    std::uint32_t bit_errors{};
    std::uint32_t bus_off{};
    std::uint32_t submitted{};
    std::uint32_t tx_error_capture{};
};

struct BusStatus {
    std::uint16_t tx_errors{};
    std::uint16_t rx_errors{};
    std::uint32_t bus_errors{};
    bool bus_off{false};

    bool transmit_fault{false};
    bool transmit_pending{false};

    std::uint64_t transmit_completed_us{};

    bool transmit_completed_is_exact{false};
};

enum class TransmitClass : std::uint8_t { kData, kControl };

struct TransmitOptions {
    std::uint32_t access_timeout_ms{};
    bool wait_confirmation{true};

    std::optional<std::uint32_t> overall_timeout_ms{std::nullopt};
    TransmitClass priority{TransmitClass::kData};
    std::optional<std::uint64_t> deadline_us{std::nullopt};
};

enum class PhysicalSelection : std::uint8_t { kIdleOnly, kReplaceProtocol };

class Bus {
  public:
    Bus() = default;
    Bus(const Bus&) = delete;
    Bus& operator=(const Bus&) = delete;
    Bus(Bus&&) = delete;
    Bus& operator=(Bus&&) = delete;
    virtual ~Bus() = default;
    [[nodiscard]] virtual std::optional<BusCounters> counters() const {
        return std::nullopt;
    }
    [[nodiscard]] virtual std::uint32_t clock_hz() const = 0;
    [[nodiscard]] virtual BusResult open(const BusOptions& options) = 0;
    [[nodiscard]] virtual BusResult close() = 0;

    [[nodiscard]] virtual unsigned physical_count() const {
        return 1;
    }
    [[nodiscard]] virtual BusResult
    select_physical(unsigned index,
                    [[maybe_unused]] PhysicalSelection selection = PhysicalSelection::kIdleOnly) {
        return index == 1 ? BusResult::kOk : BusResult::kInvalid;
    }
    virtual void allow_iso_sharing([[maybe_unused]] bool enabled) {}
    [[nodiscard]] virtual bool has_companion() const {
        return false;
    }
    [[nodiscard]] virtual bool periodic_allowed() const {
        return true;
    }
    [[nodiscard]] virtual bool route_available([[maybe_unused]] Route route) const {
        return true;
    }
    [[nodiscard]] virtual BusResult claim_route([[maybe_unused]] Route route) {
        return BusResult::kOk;
    }
    virtual void release_route([[maybe_unused]] Route route,
                               [[maybe_unused]] std::uint64_t quarantine_until = 0) {}
    [[nodiscard]] virtual BusResult
    configure_routes([[maybe_unused]] std::span<const Route> routes) {
        return BusResult::kOk;
    }
    [[nodiscard]] virtual bool compatible([[maybe_unused]] const BusOptions& options) const {
        return true;
    }

    [[nodiscard]] virtual BusResult submit_transmit(const Frame& frame, TransmitOptions options) {
        options.wait_confirmation = false;
        return send_with_options(frame, options);
    }
    [[nodiscard]] virtual std::optional<BusResult>
    poll_transmit([[maybe_unused]] bool abort_on_error) {
        return std::nullopt;
    }

    [[nodiscard]] virtual BusResult abort_transmit() {
        return close();
    }
    [[nodiscard]] virtual bool is_open() const = 0;

    [[nodiscard]] virtual BusResult send(const Frame& frame, std::uint32_t timeout_ms,
                                         bool wait_confirmation,
                                         Cancellation* cancellation = nullptr) = 0;
    [[nodiscard]] virtual BusResult send_with_options(const Frame& frame, TransmitOptions options,
                                                      Cancellation* cancellation = nullptr) {
        return send(frame,
                    std::min(options.access_timeout_ms,
                             options.overall_timeout_ms.value_or(options.access_timeout_ms)),
                    options.wait_confirmation, cancellation);
    }
    [[nodiscard]] virtual BusResult receive(Frame& frame, std::uint32_t timeout_ms,
                                            Cancellation* cancellation = nullptr) = 0;

    [[nodiscard]] virtual std::uint32_t receive_timeout_quantum_us() const {
        constexpr std::uint32_t kMicrosPerMillisecond = 1000;
        return kMicrosPerMillisecond;
    }
    [[nodiscard]] virtual std::optional<BusStatus> status() const = 0;
    virtual void discard_received() = 0;

    virtual void poll() = 0;
};
}
#endif
