#include "cmd_core/periodic.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/transmit.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace obd2::cmd {
namespace {
constexpr std::size_t kDigitsPerByte = 2;

[[nodiscard]] std::uint64_t saturating_add(std::uint64_t lhs, std::uint64_t rhs) {
    const auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    return lhs > kMaximum - rhs ? kMaximum : lhs + rhs;
}

[[nodiscard]] std::uint64_t next_due(std::uint64_t due_us, std::uint64_t now_us,
                                     std::uint64_t period_us) {
    const auto kMaximum = std::numeric_limits<std::uint64_t>::max();

    if (period_us == 0 || due_us > now_us || due_us == kMaximum) {
        return due_us;
    }
    const auto kElapsed = now_us - due_us;
    const auto kPeriods = kElapsed / period_us;
    if (kPeriods == kMaximum) {
        return kMaximum;
    }
    const auto kSteps = kPeriods + 1;
    if (kSteps > (kMaximum - due_us) / period_us) {
        return kMaximum;
    }
    return due_us + (kSteps * period_us);
}
std::size_t payload_size(const PeriodicDefinition& definition, std::string_view hex) {
    if (!hex.empty()) {
        return hex.size() / kDigitsPerByte;
    }
    return definition.transfer ? definition.transfer->payload.size() : 0;
}
bool valid_payload_size(const PeriodicDefinition& definition, std::size_t size) {
    return !definition.transfer ||
           (size != 0 &&
            (!definition.transfer->iso || size <= std::numeric_limits<std::uint32_t>::max()));
}
void save_payload(PeriodicDefinition& saved, std::string_view hex, std::span<std::uint8_t> bytes) {
    if (!saved.transfer) {
        return;
    }
    if (hex.empty()) {
        std::ranges::copy(saved.transfer->payload, bytes.begin());
    } else {
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            bytes[index] = static_cast<std::uint8_t>(
                hex_number(hex.substr(index * kDigitsPerByte, kDigitsPerByte)).value_or(0));
        }
    }
    saved.transfer->payload = bytes;
}
}

PeriodicMessages& PeriodicMessages::operator=(PeriodicMessages&& other) noexcept {
    if (this != &other) {
        clear();
        head_ = std::move(other.head_);
        allocate_ = other.allocate_;
        next_handle_ = other.next_handle_;
        next_registration_ = other.next_registration_;
    }
    return *this;
}

PeriodicMessages::~PeriodicMessages() {
    clear();
}

void PeriodicMessages::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}

PeriodicHandle PeriodicMessages::next_handle() {
    for (;;) {
        const auto kCandidate = next_handle_;
        next_handle_ =
            kCandidate == std::numeric_limits<PeriodicHandle>::max() ? 1 : kCandidate + 1;
        if (find(kCandidate) == nullptr) {
            return kCandidate;
        }
    }
}

PeriodicAddResult PeriodicMessages::add(const PeriodicDefinition& definition) {
    return insert(definition, std::nullopt);
}

PeriodicAddResult PeriodicMessages::add_at(const PeriodicDefinition& definition,
                                           std::uint64_t registered_at_us, PeriodicStart start) {
    if (definition.period_ms > kMaximumPeriodMs) {
        return {.result = PeriodicInsert::kInvalid};
    }
    const auto kPeriodUs = definition.period_ms * kMicrosecondsPerMillisecond;
    const auto kFirstDue = start == PeriodicStart::kAfterPeriod
                               ? saturating_add(registered_at_us, kPeriodUs)
                               : registered_at_us;
    return insert(definition, kFirstDue);
}

PeriodicAddResult PeriodicMessages::add_segmented_at(const PeriodicDefinition& definition,
                                                     std::string_view hex_payload,
                                                     std::uint64_t registered_at_us,
                                                     PeriodicStart start) {
    if (!definition.transfer || hex_payload.empty() || hex_payload.size() % kDigitsPerByte != 0 ||
        !valid_request_text(hex_payload) || definition.period_ms > kMaximumPeriodMs) {
        return {.result = PeriodicInsert::kInvalid};
    }
    const auto kFirstDue =
        start == PeriodicStart::kAfterPeriod
            ? saturating_add(registered_at_us, definition.period_ms * kMicrosecondsPerMillisecond)
            : registered_at_us;
    return insert(definition, kFirstDue, hex_payload);
}
PeriodicAddResult PeriodicMessages::insert(const PeriodicDefinition& definition,
                                           std::optional<std::uint64_t> first_due_us,
                                           std::string_view hex_payload) {
    if (!can::valid_frame(definition.frame) ||
        definition.format.extended != definition.frame.extended ||
        definition.period_ms > kMaximumPeriodMs) {
        return {.result = PeriodicInsert::kInvalid};
    }
    const auto kPayloadSize = payload_size(definition, hex_payload);
    if (kPayloadSize > std::numeric_limits<std::size_t>::max() - sizeof(Node) ||
        !valid_payload_size(definition, kPayloadSize)) {
        return {.result = PeriodicInsert::kInvalid};
    }

    void* storage = allocate_(sizeof(Node) + kPayloadSize);
    if (storage == nullptr) {
        return {.result = PeriodicInsert::kOutOfMemory};
    }
    auto saved = definition;
    const auto kBytes =
        std::span{static_cast<std::uint8_t*>(storage), sizeof(Node) + kPayloadSize}.subspan(
            sizeof(Node));
    save_payload(saved, hex_payload, kBytes);
    const auto kHandle = next_handle();
    OwnedNode node{std::construct_at(
        static_cast<Node*>(storage),
        Node{.job = {.handle = kHandle, .definition = saved, .registration = next_registration_++},
             .next_due_us = first_due_us,
             .next = nullptr})};
    node->next = std::move(head_);
    head_ = std::move(node);
    return {.result = PeriodicInsert::kAdded, .handle = kHandle};
}
bool PeriodicMessages::reschedule(PeriodicHandle handle, std::uint64_t registration,
                                  const PeriodicPolicy& policy, std::uint64_t now_us) {
    for (Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->job.handle == handle && node->job.registration == registration) {
            advance(*node, now_us, policy);
            return true;
        }
    }
    return false;
}

bool PeriodicMessages::erase(PeriodicHandle handle) {
    OwnedNode* link = &head_;
    while (*link) {
        if ((*link)->job.handle == handle) {
            auto removed = std::move(*link);
            *link = std::move(removed->next);
            return true;
        }
        link = &(*link)->next;
    }
    return false;
}

const PeriodicJob* PeriodicMessages::find(PeriodicHandle handle) const {
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->job.handle == handle) {
            return &node->job;
        }
    }
    return nullptr;
}

void PeriodicMessages::clear() {
    while (head_) {
        auto next = std::move(head_->next);
        head_ = std::move(next);
    }
}

void PeriodicMessages::reset() {
    clear();
    next_handle_ = 1;
}

std::size_t PeriodicMessages::size() const {
    std::size_t count = 0;
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        ++count;
    }
    return count;
}

std::optional<std::uint64_t> PeriodicMessages::next_deadline_us() const {
    std::optional<std::uint64_t> earliest;
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->exhausted) {
            continue;
        }
        const auto kDue = node->next_due_us.value_or(0);
        if (!earliest || kDue < *earliest) {
            earliest = kDue;
        }
    }
    return earliest;
}

bool PeriodicMessages::prepare_due(Node& node, std::uint64_t now_us, const PeriodicPolicy& policy) {
    if (node.exhausted) {
        return false;
    }
    const auto kPeriodUs = node.job.definition.period_ms * kMicrosecondsPerMillisecond;
    if (!node.next_due_us) {
        node.next_due_us = policy.start == PeriodicStart::kImmediately
                               ? now_us
                               : saturating_add(now_us, kPeriodUs);
    }
    return now_us >= *node.next_due_us;
}
std::size_t PeriodicMessages::poll(std::uint64_t now_us, bool transmit_allowed,
                                   const PeriodicPolicy& policy, PeriodicSink& sink) {
    if (!transmit_allowed) {
        return 0;
    }
    std::size_t sent = 0;
    for (Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (!prepare_due(*node, now_us, policy)) {
            continue;
        }
        if (!sink.send(node->job)) {

            break;
        }
        ++sent;
        const auto kServicedAt = std::max(now_us, sink.service_time_us().value_or(now_us));
        advance(*node, kServicedAt, policy);
    }
    return sent;
}
void PeriodicMessages::advance(Node& node, std::uint64_t serviced_at_us,
                               const PeriodicPolicy& policy) {
    const auto kPeriodUs = node.job.definition.period_ms * kMicrosecondsPerMillisecond;
    const auto kNext =
        policy.missed == PeriodicMissedDeadline::kDelayFromNow
            ? saturating_add(serviced_at_us, kPeriodUs)
            : next_due(node.next_due_us.value_or(serviced_at_us), serviced_at_us, kPeriodUs);
    node.next_due_us = kNext;

    node.exhausted = kPeriodUs != 0 && kNext <= serviced_at_us;
}
}
