#include "cmd_core/j1939_filter.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace obd2::j1939 {
namespace {
constexpr char kTargetSeparator = ',';
constexpr std::size_t kAddressHexDigits = 2;
}
std::optional<PgnFilter> parse_pgn_filter(std::string_view arguments) {
    const auto kSeparator = arguments.find(kTargetSeparator);
    if (kSeparator == std::string_view::npos) {
        const auto kPgn = parse_pgn(arguments);
        if (!kPgn) {
            return std::nullopt;
        }
        return PgnFilter{.pgn = *kPgn, .target = std::nullopt};
    }

    if (arguments.find(kTargetSeparator, kSeparator + 1) != std::string_view::npos) {
        return std::nullopt;
    }
    const auto kPgn = parse_pgn(arguments.substr(0, kSeparator));
    const auto kTargetText = arguments.substr(kSeparator + 1);
    if (!kPgn || kTargetText.size() != kAddressHexDigits) {
        return std::nullopt;
    }
    const auto kTarget = parse_hex_byte(kTargetText);
    if (!kTarget) {
        return std::nullopt;
    }
    return PgnFilter{.pgn = *kPgn, .target = kTarget};
}

MatchResult match_pgn_filter(const PgnFilter& filter, const CanIdFields& frame) noexcept {
    if (frame.pgn != filter.pgn) {
        return MatchResult::kReject;
    }
    if (!is_pdu1(filter.pgn)) {
        return MatchResult::kPass;
    }
    if (!filter.target) {
        return MatchResult::kPass;
    }
    const auto kTarget = *filter.target;
    if (kTarget == kBroadcastAddress) {
        return frame.destination == kBroadcastAddress ? MatchResult::kPass : MatchResult::kReject;
    }
    return frame.destination == kTarget || frame.destination == kBroadcastAddress
               ? MatchResult::kPass
               : MatchResult::kReject;
}

bool PgnFilterBank::target_matches(const PgnFilter& filter, std::uint8_t destination) noexcept {
    if (!is_pdu1(filter.pgn) || !filter.target) {
        return true;
    }
    if (*filter.target == kBroadcastAddress) {
        return destination == kBroadcastAddress;
    }
    return destination == *filter.target || destination == kBroadcastAddress;
}

PgnFilterBank::PgnFilterBank(PgnFilterAllocate allocate)
    : allocate_(allocate == nullptr ? std::malloc : allocate) {}

PgnFilterBank& PgnFilterBank::operator=(PgnFilterBank&& other) noexcept {
    if (this != &other) {
        clear();
        head_ = std::move(other.head_);
        retained_classifiers_ = std::move(other.retained_classifiers_);
        contexts_ = std::move(other.contexts_);
        allocate_ = other.allocate_;
        filter_allocation_failed_ = other.filter_allocation_failed_;
        transport_allocation_failed_ = other.transport_allocation_failed_;
    }
    return *this;
}

PgnFilterBank::~PgnFilterBank() {
    clear();
}

void PgnFilterBank::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}

void PgnFilterBank::ContextDeleter::operator()(Context* context) const {
    std::destroy_at(context);

    std::free(context);
}

PgnFilterCopyResult PgnFilterBank::copy_filters_from(const PgnFilterBank& source) {
    if (this == &source) {
        return PgnFilterCopyResult::kCopied;
    }
    clear();
    OwnedNode* tail = &head_;
    for (const Node* node = source.head_.get(); node != nullptr; node = node->next.get()) {
        void* const kStorage = allocate_(sizeof(Node));
        if (kStorage == nullptr) {
            filter_allocation_failed_ = true;
            return PgnFilterCopyResult::kOutOfMemory;
        }
        OwnedNode copy{std::construct_at(static_cast<Node*>(kStorage),
                                         Node{.filter = node->filter, .next = nullptr})};
        *tail = std::move(copy);
        tail = &(*tail)->next;
    }
    return PgnFilterCopyResult::kCopied;
}

bool PgnFilterBank::add(const PgnFilter& filter) {
    void* storage = allocate_(sizeof(Node));
    if (storage == nullptr) {
        filter_allocation_failed_ = true;
        return false;
    }
    OwnedNode node{
        std::construct_at(static_cast<Node*>(storage), Node{.filter = filter, .next = nullptr})};
    node->next = std::move(head_);
    head_ = std::move(node);
    return true;
}

void PgnFilterBank::clear_contexts() {
    while (contexts_) {
        auto next = std::move(contexts_->next);
        contexts_ = std::move(next);
    }
}

void PgnFilterBank::clear_nodes(OwnedNode& head) {
    while (head) {
        auto next = std::move(head->next);
        head = std::move(next);
    }
}

void PgnFilterBank::clear_filters_keep_classifiers() {
    while (head_) {
        auto node = std::move(head_);
        head_ = std::move(node->next);
        node->next = std::move(retained_classifiers_);
        retained_classifiers_ = std::move(node);
    }
    reset_transport_contexts();
    filter_allocation_failed_ = false;
}

bool PgnFilterBank::classifies_chain(const Node* head, const CanIdFields& id) {
    for (const auto* node = head; node != nullptr; node = node->next.get()) {
        if (match_pgn_filter(node->filter, id) == MatchResult::kPass) {
            return true;
        }
    }
    return false;
}

bool PgnFilterBank::classifies(const can::Frame& frame) const {
    if (!head_ && !retained_classifiers_) {
        return false;
    }
    if (!frame.extended) {
        return true;
    }
    const auto kId = decode_can_id(frame.id, frame.extended);
    if (!kId) {
        return false;
    }
    if (head_ && (kId->pgn == kTransportControlPgn || kId->pgn == kTransportDataPgn ||
                  kId->pgn == kAcknowledgementPgn)) {
        return true;
    }
    return classifies_chain(head_.get(), *kId) ||
           classifies_chain(retained_classifiers_.get(), *kId);
}

void PgnFilterBank::clear() {
    clear_nodes(head_);
    clear_nodes(retained_classifiers_);
    clear_contexts();
    filter_allocation_failed_ = false;
    transport_allocation_failed_ = false;
}

void PgnFilterBank::reset_transport_contexts() {
    clear_contexts();
    transport_allocation_failed_ = false;
}

void PgnFilterBank::forget_transport(Pgn pgn, CanAddress endpoints) {
    remove_contexts({.pgn = pgn, .source = endpoints.source, .destination = endpoints.destination},
                    false);
}
}
