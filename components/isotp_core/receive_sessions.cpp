#include "isotp_core/receive_sessions.hpp"

#include "can_core/bus.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/reassembler.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
namespace obd2::isotp {
namespace {
bool same_address(const Address& left, const Address& right) {
    return left.id == right.id && left.extended == right.extended &&
           left.extension == right.extension;
}
std::uint64_t deadline(std::uint64_t at, std::uint64_t timeout) {
    constexpr auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    return at + (timeout > kMaximum - at ? kMaximum - at : timeout);
}
}
class ReceiveSessions::Node final {
    friend class ReceiveSessions;

  public:
    Node(std::span<std::uint8_t> storage, Address address, ReceiveOptions options)
        : address_(address), receiver_(storage, address, options) {}
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;
    Node(Node&&) = delete;
    Node& operator=(Node&&) = delete;
    ~Node() = default;

  private:
    Address address_;
    Reassembler receiver_;
    std::optional<std::uint64_t> deadline_;
    std::optional<std::uint8_t> block_remaining_;
    bool waiting_for_flow_confirmation_{false};
    bool flow_control_known_{false};
    std::optional<std::uint64_t> flow_confirmed_lower_bound_us_;
    OwnedNode next_;
};
ReceiveSessions::~ReceiveSessions() {
    clear();
}
void ReceiveSessions::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}
ReceiveSessions::Node* ReceiveSessions::find(const Address& address) const {
    for (auto* node = head_.get(); node != nullptr; node = node->next_.get()) {
        if (same_address(node->address_, address)) {
            return node;
        }
    }
    return nullptr;
}
bool ReceiveSessions::reserve(const Pci& pci, const Address& address) {
    const auto kLength = std::size_t{pci.message_length};
    if (kLength > std::numeric_limits<std::size_t>::max() - sizeof(Node)) {
        return false;
    }
    void* storage = allocate_(sizeof(Node) + kLength);
    if (storage == nullptr) {
        return false;
    }
    const std::span kStorage{static_cast<std::uint8_t*>(storage), sizeof(Node) + kLength};
    const auto kPayload = kStorage.subspan(sizeof(Node));
    prepared_.reset(
        std::construct_at(static_cast<Node*>(storage), kPayload, address, options_.receive));
    return true;
}
PrepareReception ReceiveSessions::prepare(const can::Frame& frame, const Address& address) {
    discard_prepared();
    if (!matches_address(address, frame)) {
        return PrepareReception::kIgnored;
    }
    const auto kPci = decode(frame, address.extension.has_value(), options_.receive.zero_single);
    if (!kPci || (kPci->kind == Kind::kFirst && frame.dlc != can::kMaximumDataLength) ||
        (kPci->kind == Kind::kSingle && options_.receive.require_padding &&
         frame.dlc != can::kMaximumDataLength)) {
        return PrepareReception::kMalformed;
    }
    if (kPci->kind != Kind::kFirst) {
        return kPci->kind == Kind::kFlow ? PrepareReception::kIgnored : PrepareReception::kReady;
    }
    return reserve(*kPci, address) ? PrepareReception::kReady : PrepareReception::kOverflow;
}
void ReceiveSessions::discard_prepared() {
    prepared_.reset();
}
SessionReception ReceiveSessions::accept_first(const can::Frame& frame, const Address& address) {
    if (!prepared_ || !same_address(prepared_->address_, address)) {
        return {.transport = {.event = ReceiveEvent::kMalformed}, .payload = {}};
    }
    auto result = prepared_->receiver_.accept(frame);
    if (result.event != ReceiveEvent::kStarted) {
        discard_prepared();
        return {.transport = result, .payload = {}};
    }
    if (const auto* const kOld = find(address)) {
        result.replaced = kOld->receiver_.active();
    }
    erase(address);
    prepared_->next_ = std::move(head_);
    head_ = std::move(prepared_);
    return {.transport = result, .payload = {}};
}
SessionReception ReceiveSessions::accept(const can::Frame& frame, const Address& address,
                                         std::uint64_t arrival_us) {
    if (!matches_address(address, frame)) {
        return {};
    }
    const auto kPci = decode(frame, address.extension.has_value(), options_.receive.zero_single);
    if (!kPci) {
        return {.transport = {.event = ReceiveEvent::kMalformed}, .payload = {}};
    }
    if (kPci->kind == Kind::kFirst) {
        return accept_first(frame, address);
    }
    if (kPci->kind == Kind::kSingle) {
        if (options_.receive.require_padding && frame.dlc != can::kMaximumDataLength) {
            return {.transport = {.event = ReceiveEvent::kMalformed}, .payload = {}};
        }
        const auto* const kOld = find(address);
        const bool kReplaced = kOld != nullptr && kOld->receiver_.active();
        abort(address);
        return {.transport = {.event = ReceiveEvent::kComplete, .replaced = kReplaced},
                .payload = std::span{frame.data}.subspan(kPci->data_offset, kPci->data_size)};
    }
    return kPci->kind == Kind::kConsecutive ? accept_consecutive(frame, address, arrival_us)
                                            : SessionReception{};
}
bool ReceiveSessions::arrival_eligible(const Node& node, std::uint64_t arrival_us, bool& expired) {
    expired = false;
    if (node.waiting_for_flow_confirmation_ ||
        (node.block_remaining_ && *node.block_remaining_ == 0)) {
        return false;
    }
    if (node.flow_confirmed_lower_bound_us_ && arrival_us < *node.flow_confirmed_lower_bound_us_) {

        return false;
    }
    if (node.deadline_ && arrival_us > *node.deadline_) {
        expired = true;
        return false;
    }
    return true;
}
void ReceiveSessions::advance_block(Node& node, std::uint64_t arrival_us) const {
    if (node.block_remaining_) {
        --*node.block_remaining_;
    }
    node.deadline_ = node.block_remaining_ && *node.block_remaining_ == 0
                         ? std::nullopt
                         : std::optional{deadline(arrival_us, options_.consecutive_timeout_us)};
}
SessionReception ReceiveSessions::accept_consecutive(const can::Frame& frame,
                                                     const Address& address,
                                                     std::uint64_t arrival_us) {
    auto* node = find(address);
    if (node == nullptr) {
        return {};
    }
    bool expired = false;
    if (!arrival_eligible(*node, arrival_us, expired)) {
        if (!expired) {
            return {};
        }
        abort(address);
        return {.transport = {.event = ReceiveEvent::kTimeout}, .payload = {}};
    }
    const auto kReception = node->receiver_.accept(frame);
    if (kReception.event == ReceiveEvent::kProgress) {
        advance_block(*node, arrival_us);
    } else if (kReception.event == ReceiveEvent::kComplete) {
        node->deadline_.reset();
        return {.transport = kReception, .payload = node->receiver_.payload()};
    } else if (!node->receiver_.active()) {
        abort(address);
    }
    return {.transport = kReception, .payload = {}};
}
bool ReceiveSessions::flow_confirmed(const Address& address, std::uint64_t at_us) {
    return flow_confirmed(address,
                          ReceiveFlow{.at_us = at_us, .actual_arrival_lower_bound_us = at_us});
}
bool ReceiveSessions::flow_confirmed(const Address& address, ReceiveFlow flow) {
    auto* node = find(address);
    if (node == nullptr || !node->receiver_.active()) {
        return false;
    }
    node->block_remaining_ = flow.block_size == 0 ? std::nullopt : std::optional{flow.block_size};
    node->flow_control_known_ = true;
    node->deadline_ = deadline(flow.at_us, options_.consecutive_timeout_us);
    node->flow_confirmed_lower_bound_us_ = flow.actual_arrival_lower_bound_us;
    node->waiting_for_flow_confirmation_ = false;
    return true;
}
bool ReceiveSessions::flow_pending(const Address& address) {
    auto* node = find(address);
    if (node == nullptr || !node->receiver_.active()) {
        return false;
    }
    node->waiting_for_flow_confirmation_ = true;
    node->block_remaining_.reset();
    node->deadline_.reset();
    return true;
}
bool ReceiveSessions::flow_wait(const Address& address, [[maybe_unused]] std::uint64_t at_us) {
    auto* node = find(address);
    if (node == nullptr || !node->receiver_.active()) {
        return false;
    }
    node->block_remaining_ = 0;
    node->flow_control_known_ = true;
    node->deadline_.reset();
    return true;
}
bool ReceiveSessions::can_observe_flow(const Address& address) const {
    const auto* const kNode = find(address);
    return kNode != nullptr && kNode->receiver_.active() &&
           (!kNode->flow_control_known_ ||
            (kNode->block_remaining_ && *kNode->block_remaining_ == 0));
}
bool ReceiveSessions::flow_needed(const Address& address) const {
    const auto* const kNode = find(address);
    return kNode != nullptr && kNode->receiver_.active() && kNode->block_remaining_ &&
           *kNode->block_remaining_ == 0;
}
std::optional<std::uint64_t> ReceiveSessions::next_deadline() const {
    std::optional<std::uint64_t> earliest;
    for (auto* node = head_.get(); node != nullptr; node = node->next_.get()) {
        if (node->deadline_ && (!earliest || *node->deadline_ < *earliest)) {
            earliest = node->deadline_;
        }
    }
    return earliest;
}
std::optional<ExpiredReception> ReceiveSessions::expired_prefix(std::uint64_t now_us) const {
    for (auto* node = head_.get(); node != nullptr; node = node->next_.get()) {
        if (node->deadline_ && now_us >= *node->deadline_) {
            return ExpiredReception{.address = node->address_,
                                    .received_prefix = node->receiver_.received_prefix()};
        }
    }
    return std::nullopt;
}
std::optional<Address> ReceiveSessions::expire(std::uint64_t now_us) {
    const auto kExpired = expired_prefix(now_us);
    if (!kExpired) {
        return std::nullopt;
    }
    const auto kAddress = kExpired->address;
    erase(kAddress);
    return kAddress;
}
void ReceiveSessions::release_completed(const Address& address) {
    const auto* const kNode = find(address);
    if (kNode != nullptr && !kNode->receiver_.active()) {
        erase(address);
    }
}
void ReceiveSessions::abort(const Address& address) {
    if (prepared_ && same_address(prepared_->address_, address)) {
        discard_prepared();
    }
    erase(address);
}
void ReceiveSessions::erase(const Address& address) {
    for (auto* link = &head_; *link; link = &((*link)->next_)) {
        if (same_address((*link)->address_, address)) {
            auto next = std::move((*link)->next_);
            *link = std::move(next);
            return;
        }
    }
}
void ReceiveSessions::clear() {
    discard_prepared();
    while (head_) {
        auto next = std::move(head_->next_);
        head_ = std::move(next);
    }
}
}
