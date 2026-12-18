#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace obd2::j1939 {
namespace {}
PgnFilterBank::Context* PgnFilterBank::find_context_by_addresses(ContextKey key) {
    for (OwnedContext* link = &contexts_; *link; link = &(*link)->next) {
        if ((*link)->key.source == key.source && (*link)->key.destination == key.destination) {
            return link->get();
        }
    }
    return nullptr;
}

PgnFilterBank::Context* PgnFilterBank::ensure_context(ContextKey key, std::uint16_t total) {
    if (Context* const kExisting = find_context_by_addresses(key); kExisting != nullptr) {

        if (kExisting->key.pgn != key.pgn) {
            return nullptr;
        }
        kExisting->total = total;
        kExisting->received = 0;
        kExisting->window = {};
        return kExisting;
    }
    void* const kStorage = allocate_(sizeof(Context));
    if (kStorage == nullptr) {
        transport_allocation_failed_ = true;
        return nullptr;
    }
    OwnedContext context{std::construct_at(
        static_cast<Context*>(kStorage),
        Context{.key = key, .total = total, .received = 0, .window = {}, .next = nullptr})};
    context->next = std::move(contexts_);
    contexts_ = std::move(context);
    return contexts_.get();
}

void PgnFilterBank::remove_contexts(ContextKey key, bool reverse_direction) {
    OwnedContext* link = &contexts_;
    while (*link) {
        Context* const kContext = link->get();
        const bool kSame =
            kContext->key.source == key.source && kContext->key.destination == key.destination;
        const bool kReverse = reverse_direction && kContext->key.source == key.destination &&
                              kContext->key.destination == key.source;
        if (kContext->key.pgn == key.pgn && (kSame || kReverse)) {
            OwnedContext removed = std::move(*link);
            *link = std::move(removed->next);
            continue;
        }
        link = &kContext->next;
    }
}

bool PgnFilterBank::context_matches(const Context& context) const noexcept {
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->filter.pgn == context.key.pgn &&
            target_matches(node->filter, context.key.destination)) {
            return true;
        }
    }
    return false;
}

bool PgnFilterBank::context_expects_sequence(const Context& context,
                                             std::uint8_t sequence) noexcept {
    return sequence == static_cast<std::uint8_t>(context.received + 1);
}

bool PgnFilterBank::endpoint_accepts_data(const CanIdFields& id) const noexcept {
    for (const Context* context = contexts_.get(); context != nullptr;
         context = context->next.get()) {
        if (context->key.source == id.source && context->key.destination == id.destination &&
            context->window.remaining != 0) {
            return true;
        }
    }
    return false;
}

bool PgnFilterBank::endpoint_sequence_error(const CanIdFields& id,
                                            std::uint8_t sequence) const noexcept {
    for (const Context* context = contexts_.get(); context != nullptr;
         context = context->next.get()) {
        if (context->key.source == id.source && context->key.destination == id.destination &&
            !context_expects_sequence(*context, sequence)) {
            return true;
        }
    }
    return false;
}

void PgnFilterBank::remove_endpoint_contexts(const CanIdFields& id) {
    OwnedContext* link = &contexts_;
    while (*link) {
        Context* const kContext = link->get();
        if (kContext->key.source == id.source && kContext->key.destination == id.destination) {
            OwnedContext removed = std::move(*link);
            *link = std::move(removed->next);
            continue;
        }
        link = &kContext->next;
    }
}

bool PgnFilterBank::advance_endpoint_contexts(const CanIdFields& id) {
    bool matched = false;
    OwnedContext* link = &contexts_;
    while (*link) {
        Context* const kContext = link->get();
        if (kContext->key.source != id.source || kContext->key.destination != id.destination) {
            link = &kContext->next;
            continue;
        }
        ++kContext->received;
        if (kContext->window.remaining && *kContext->window.remaining != 0) {
            --*kContext->window.remaining;
        }
        matched = context_matches(*kContext) || matched;
        if (kContext->received < kContext->total) {
            link = &kContext->next;
            continue;
        }
        OwnedContext removed = std::move(*link);
        *link = std::move(removed->next);
    }
    return matched;
}
}
