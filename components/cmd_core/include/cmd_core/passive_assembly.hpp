#ifndef OBD2_CMD_CORE_PASSIVE_ASSEMBLY_HPP
#define OBD2_CMD_CORE_PASSIVE_ASSEMBLY_HPP
#include "can_core/bus.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/receive_sessions.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
namespace obd2::cmd {
enum class PassiveReceiveEvent : std::uint8_t {
    kIgnored,
    kStarted,
    kProgress,
    kComplete,
    kOverflow,
    kFailed
};
struct PassiveReceiveResult {
    PassiveReceiveEvent event{PassiveReceiveEvent::kIgnored};
    bool replaced{false};

    std::span<const std::uint8_t> payload;
};
enum class PassiveFlowEvent : std::uint8_t { kIgnored, kConfirmed, kWait, kAborted };

class PassiveReceiveAssembly final {
  public:
    explicit PassiveReceiveAssembly(const State& state);
    PassiveReceiveAssembly(const PassiveReceiveAssembly&) = delete;
    PassiveReceiveAssembly& operator=(const PassiveReceiveAssembly&) = delete;
    PassiveReceiveAssembly(PassiveReceiveAssembly&&) = delete;
    PassiveReceiveAssembly& operator=(PassiveReceiveAssembly&&) = delete;
    ~PassiveReceiveAssembly();
    [[nodiscard]] PassiveReceiveResult accept(const can::Frame& frame, std::uint64_t arrival_us);

    [[nodiscard]] PassiveFlowEvent observe_flow(const can::Frame& frame, std::uint64_t arrival_us);

    void expire(std::uint64_t now_us);
    [[nodiscard]] std::optional<std::uint64_t> next_deadline() const;
    void release_completed();
    void clear();
    void ignore_address_extension(bool ignore) {
        ignore_address_extension_ = ignore;
    }
    [[nodiscard]] std::size_t completed_messages() const {
        return completed_messages_;
    }

  private:
    [[nodiscard]] isotp::Address address(const can::Frame& frame) const;
    [[nodiscard]] std::optional<isotp::Address> flow_peer(const can::Frame& frame) const;
    [[nodiscard]] std::optional<isotp::Address>
    paired_peer(const can::Frame& frame, std::optional<std::uint8_t> extension) const;
    [[nodiscard]] PassiveReceiveResult reception_result(const isotp::Address& address,
                                                        const isotp::SessionReception& reception);
    [[nodiscard]] PassiveFlowEvent
    apply_flow_control(std::uint8_t status, const isotp::Address& peer, isotp::ReceiveFlow flow);
    const State* state_;
    bool ignore_address_extension_{false};
    isotp::ReceiveSessions sessions_;
    std::optional<isotp::Address> completed_address_;
    std::size_t completed_messages_{};
};
}
#endif
