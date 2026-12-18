#include "cmd_core/j1939_receive.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace obd2::j1939 {

ResponseReceiver::Node::Node(SessionKey key, ReceiveOptions options, ReceiveAllocate allocate)
    : peer_(key.peer), destination_(key.destination), session_(options, allocate), next_(nullptr) {}

ResponseReceiver::ResponseReceiver(std::uint8_t local_address, Options options,
                                   ReceiveAllocate allocate)
    : local_address_(local_address), timing_(options.timing),
      allocate_(allocate == nullptr ? std::malloc : allocate), passive_(options.passive),
      controls_enabled_(options.controls_enabled) {}

ResponseReceiver::~ResponseReceiver() {
    clear();
}

void ResponseReceiver::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}

const ResponseReceiver::Node* ResponseReceiver::find(SessionKey key) const {
    for (const Node* node = head_.get(); node != nullptr; node = node->next_.get()) {
        if (node->peer_ == key.peer && node->destination_ == key.destination) {
            return node;
        }
    }
    return nullptr;
}

ResponseReceiver::Node* ResponseReceiver::find(SessionKey key) {
    for (OwnedNode* link = &head_; *link; link = &(*link)->next_) {
        if ((*link)->peer_ == key.peer && (*link)->destination_ == key.destination) {
            return link->get();
        }
    }
    return nullptr;
}

ResponseReceiver::Node* ResponseReceiver::ensure(SessionKey key) {
    for (OwnedNode* link = &head_; *link; link = &(*link)->next_) {
        if ((*link)->peer_ == key.peer && (*link)->destination_ == key.destination) {
            return link->get();
        }
    }
    void* const kStorage = allocate_(sizeof(Node));
    if (kStorage == nullptr) {
        return nullptr;
    }
    const ReceiveOptions kOptions{.local_address = passive_ ? key.destination : local_address_,
                                  .peer_address = key.peer,
                                  .max_packets_per_cts = kMaximumPackets,
                                  .passive = passive_,
                                  .controls_enabled = controls_enabled_,
                                  .timing = timing_};
    OwnedNode node{std::construct_at(static_cast<Node*>(kStorage), key, kOptions, allocate_)};
    node->next_ = std::move(head_);
    head_ = std::move(node);
    return head_.get();
}

bool ResponseReceiver::announcement_addressed(const ControlFrame& control) const noexcept {
    if (control.control == Control::kBam) {
        return control.destination == kBroadcastAddress;
    }
    if (control.control != Control::kRts) {
        return false;
    }

    return passive_ ? control.destination != kBroadcastAddress
                    : control.destination == local_address_;
}

ReceiveEvent ResponseReceiver::observe(const can::Frame& frame, std::uint64_t arrival_us) {
    const auto kControl = decode_control(frame);
    if (kControl && (kControl->control == Control::kBam || kControl->control == Control::kRts)) {
        if (!announcement_addressed(*kControl)) {
            return ReceiveEvent::kIgnored;
        }
        const SessionKey kKey{.peer = kControl->source, .destination = kControl->destination};

        if (!valid_announcement(*kControl) && find(kKey) == nullptr) {
            return ReceiveEvent::kMalformed;
        }
        Node* const kNode = ensure(kKey);
        if (kNode == nullptr) {
            return ReceiveEvent::kOverflow;
        }
        return kNode->session_.accept(frame, arrival_us);
    }
    return observe_existing(frame, arrival_us);
}

ResponseReceiver::SessionKey
ResponseReceiver::observation_key(const CanIdFields& id,
                                  const std::optional<ControlFrame>& control) const {
    const SessionKey kForward{.peer = id.source, .destination = id.destination};
    const SessionKey kReverse{.peer = id.destination, .destination = id.source};
    if (control && control->control == Control::kCts) {
        return kReverse;
    }
    if (control && control->control == Control::kAbort) {
        const auto* node = find(kForward);
        if (node == nullptr || node->session_.pgn() != control->pgn) {
            return kReverse;
        }
    }
    return kForward;
}
ReceiveEvent ResponseReceiver::observe_existing(const can::Frame& frame, std::uint64_t arrival_us) {
    const auto kId = decode_can_id(frame.id, frame.extended);
    if (!kId || frame.remote) {
        return ReceiveEvent::kIgnored;
    }
    const auto kControl = passive_ ? decode_control(frame) : std::nullopt;
    Node* node = find(observation_key(*kId, kControl));
    if (node == nullptr) {
        return ReceiveEvent::kIgnored;
    }
    return node->session_.accept(frame, arrival_us);
}

std::optional<ResponseReceiver::TransportResponse> ResponseReceiver::take_response() {
    for (Node* node = head_.get(); node != nullptr; node = node->next_.get()) {
        const auto kResponse = node->session_.take_response();
        if (kResponse) {
            return TransportResponse{
                .frame = *kResponse, .peer = node->peer_, .destination = node->destination_};
        }
    }
    return std::nullopt;
}

void ResponseReceiver::confirmed(SessionKey key, std::uint64_t at_us) {
    Node* const kNode = find(key);
    if (kNode != nullptr) {
        kNode->session_.response_confirmed(at_us);
    }
}

bool ResponseReceiver::expire(std::uint64_t now_us) {
    return expire(now_us, [](SessionKey, Pgn) {});
}

void ResponseReceiver::cancel_all(std::uint8_t abort_reason, std::uint64_t at_us) {
    for (Node* node = head_.get(); node != nullptr; node = node->next_.get()) {
        node->session_.cancel(abort_reason, at_us);
    }
}

std::optional<std::uint64_t> ResponseReceiver::next_deadline_us() const {
    std::optional<std::uint64_t> next;
    for (const Node* node = head_.get(); node != nullptr; node = node->next_.get()) {
        const auto kDeadline = node->session_.next_deadline_us();
        if (kDeadline && (!next || *kDeadline < *next)) {
            next = kDeadline;
        }
    }
    return next;
}

std::span<const std::uint8_t> ResponseReceiver::payload(SessionKey key) const {
    const Node* const kNode = find(key);
    return kNode == nullptr ? std::span<const std::uint8_t>{} : kNode->session_.payload();
}

std::optional<ResponseReceiver::MessageView> ResponseReceiver::message(SessionKey key) const {
    const Node* const kNode = find(key);
    if (kNode == nullptr || kNode->session_.state() != ReceiveState::kComplete) {
        return std::nullopt;
    }
    const auto kPgn = kNode->session_.pgn();
    const auto kRaw = encode_can_id(
        kNode->session_.priority(), kPgn,
        {.source = key.peer, .destination = is_pdu1(kPgn) ? key.destination : kBroadcastAddress});
    const auto kId = kRaw ? decode_can_id(*kRaw, true) : std::nullopt;
    if (!kId) {
        return std::nullopt;
    }
    return MessageView{.id = *kId, .bytes = kNode->session_.payload()};
}

bool ResponseReceiver::release(SessionKey key) {
    OwnedNode* link = &head_;
    while (*link) {
        Node* const kNode = link->get();
        if (kNode->peer_ != key.peer || kNode->destination_ != key.destination) {
            link = &kNode->next_;
            continue;
        }
        const auto kState = kNode->session_.state();
        if ((kState != ReceiveState::kComplete && kState != ReceiveState::kAborted) ||
            !kNode->session_.release()) {
            return false;
        }
        OwnedNode removed = std::move(*link);
        *link = std::move(removed->next_);
        return true;
    }
    return false;
}

void ResponseReceiver::release_completed() {
    OwnedNode* link = &head_;
    while (*link) {
        Node* const kNode = link->get();
        const auto kState = kNode->session_.state();
        if ((kState == ReceiveState::kComplete || kState == ReceiveState::kAborted) &&
            kNode->session_.release()) {
            OwnedNode removed = std::move(*link);
            *link = std::move(removed->next_);
            continue;
        }
        link = &kNode->next_;
    }
}

bool ResponseReceiver::active() const {
    for (const Node* node = head_.get(); node != nullptr; node = node->next_.get()) {
        const auto kState = node->session_.state();
        if (kState == ReceiveState::kReceivingBam || kState == ReceiveState::kReceivingCmdt) {
            return true;
        }
    }
    return false;
}

bool ResponseReceiver::session_occupied(SessionKey key) const {
    const Node* const kNode = find(key);
    return kNode != nullptr && kNode->session_.occupied();
}

void ResponseReceiver::clear() {
    while (head_) {
        auto next = std::move(head_->next_);
        head_ = std::move(next);
    }
}
}
