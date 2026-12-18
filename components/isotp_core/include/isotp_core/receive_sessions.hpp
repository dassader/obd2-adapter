#ifndef OBD2_ISOTP_CORE_RECEIVE_SESSIONS_HPP
#define OBD2_ISOTP_CORE_RECEIVE_SESSIONS_HPP
#include "can_core/bus.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/reassembler.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
namespace obd2::isotp {

using SessionAllocate = void* (*)(std::size_t);
struct ReceiveSessionOptions {
    std::uint64_t consecutive_timeout_us{};
    ReceiveOptions receive{};
};
struct ReceiveFlow {
    std::uint64_t at_us{};
    std::uint8_t block_size{};

    std::optional<std::uint64_t> actual_arrival_lower_bound_us = std::nullopt;
};
enum class PrepareReception : std::uint8_t { kReady, kIgnored, kMalformed, kOverflow };
struct ExpiredReception {
    Address address;
    std::span<const std::uint8_t> received_prefix;
};
struct SessionReception {
    Reception transport{};

    std::span<const std::uint8_t> payload;
};

class ReceiveSessions final {
  public:
    explicit ReceiveSessions(ReceiveSessionOptions options, SessionAllocate allocate = std::malloc)
        : options_(options), allocate_(allocate == nullptr ? std::malloc : allocate) {}
    ReceiveSessions(const ReceiveSessions&) = delete;
    ReceiveSessions& operator=(const ReceiveSessions&) = delete;
    ReceiveSessions(ReceiveSessions&&) = delete;
    ReceiveSessions& operator=(ReceiveSessions&&) = delete;
    ~ReceiveSessions();
    [[nodiscard]] PrepareReception prepare(const can::Frame& frame, const Address& address);
    void discard_prepared();
    [[nodiscard]] SessionReception accept(const can::Frame& frame, const Address& address,
                                          std::uint64_t arrival_us);

    [[nodiscard]] bool flow_confirmed(const Address& address, std::uint64_t at_us);
    [[nodiscard]] bool flow_confirmed(const Address& address, ReceiveFlow flow);

    [[nodiscard]] bool flow_pending(const Address& address);

    [[nodiscard]] bool flow_wait(const Address& address, std::uint64_t at_us);

    [[nodiscard]] bool can_observe_flow(const Address& address) const;
    [[nodiscard]] bool flow_needed(const Address& address) const;

    [[nodiscard]] std::optional<Address> expire(std::uint64_t now_us);

    [[nodiscard]] std::optional<ExpiredReception> expired_prefix(std::uint64_t now_us) const;
    [[nodiscard]] bool pending() const {
        return head_ != nullptr;
    }
    [[nodiscard]] std::optional<std::uint64_t> next_deadline() const;
    void release_completed(const Address& address);
    void abort(const Address& address);
    void clear();

  private:
    class Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    [[nodiscard]] Node* find(const Address& address) const;
    [[nodiscard]] bool reserve(const Pci& pci, const Address& address);
    void erase(const Address& address);
    void advance_block(Node& node, std::uint64_t arrival_us) const;
    [[nodiscard]] static bool arrival_eligible(const Node& node, std::uint64_t arrival_us,
                                               bool& expired);
    [[nodiscard]] SessionReception
    accept_consecutive(const can::Frame& frame, const Address& address, std::uint64_t arrival_us);
    [[nodiscard]] SessionReception accept_first(const can::Frame& frame, const Address& address);
    ReceiveSessionOptions options_;
    SessionAllocate allocate_;
    OwnedNode head_;
    OwnedNode prepared_;
};
}
#endif
