#ifndef OBD2_ISOTP_CORE_REASSEMBLER_HPP
#define OBD2_ISOTP_CORE_REASSEMBLER_HPP
#include "can_core/bus.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
namespace obd2::isotp {
using ReceiveAddress = Address;
struct ReceiveOptions {
    bool require_padding{false};
    ZeroSingle zero_single{ZeroSingle::kReject};
};
enum class ReceiveEvent : std::uint8_t {
    kIgnored,
    kStarted,
    kProgress,
    kComplete,
    kOverflow,
    kSequenceError,
    kLengthError,
    kMalformed,
    kTimeout
};
struct Reception {
    ReceiveEvent event{ReceiveEvent::kIgnored};

    bool replaced{false};
};

class Reassembler final {
  public:
    Reassembler(std::span<std::uint8_t> storage, ReceiveAddress address,
                ReceiveOptions options = {})
        : storage_(storage), address_(address), options_(options) {}
    Reassembler(const Reassembler&) = delete;
    Reassembler& operator=(const Reassembler&) = delete;
    Reassembler(Reassembler&&) = delete;
    Reassembler& operator=(Reassembler&&) = delete;
    ~Reassembler() = default;

    [[nodiscard]] Reception accept(const can::Frame& frame);
    void abort();
    [[nodiscard]] bool active() const {
        return message_length_ != 0 && !complete_;
    }
    [[nodiscard]] std::uint32_t message_length() const {
        return message_length_;
    }
    [[nodiscard]] std::size_t received_size() const {
        return received_;
    }
    [[nodiscard]] std::span<const std::uint8_t> payload() const {
        return complete_ ? storage_.first(received_) : std::span<const std::uint8_t>{};
    }

    [[nodiscard]] std::span<const std::uint8_t> received_prefix() const {
        return storage_.first(received_);
    }

  private:
    [[nodiscard]] bool matches(const can::Frame& frame) const;
    [[nodiscard]] bool valid_start(const can::Frame& frame, const Pci& pci) const;
    [[nodiscard]] Reception start(const can::Frame& frame, const Pci& pci);
    [[nodiscard]] Reception consecutive(const can::Frame& frame, const Pci& pci);
    void append(const can::Frame& frame, const Pci& pci, std::size_t size);
    std::span<std::uint8_t> storage_;
    ReceiveAddress address_;
    ReceiveOptions options_;
    std::uint32_t message_length_{};
    std::size_t received_{};
    std::uint8_t expected_sequence_{1};
    bool complete_{false};
};
}
#endif
