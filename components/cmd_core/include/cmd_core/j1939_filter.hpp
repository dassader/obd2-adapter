#ifndef OBD2_CMD_CORE_J1939_FILTER_HPP
#define OBD2_CMD_CORE_J1939_FILTER_HPP

#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>

namespace obd2::j1939 {

struct PgnFilter {
    Pgn pgn;
    std::optional<std::uint8_t> target;
};

inline constexpr Pgn kAcknowledgementPgn{0x00E800};

struct ControlFrame;

[[nodiscard]] std::optional<PgnFilter> parse_pgn_filter(std::string_view arguments);

enum class MatchResult : std::uint8_t { kPass, kReject };

[[nodiscard]] MatchResult match_pgn_filter(const PgnFilter& filter,
                                           const CanIdFields& frame) noexcept;

using PgnFilterAllocate = void* (*)(std::size_t);
enum class PgnFilterCopyResult : std::uint8_t { kCopied, kOutOfMemory };

class PgnFilterBank final {
  public:
    PgnFilterBank() = default;
    explicit PgnFilterBank(PgnFilterAllocate allocate);
    PgnFilterBank(const PgnFilterBank&) = delete;
    PgnFilterBank& operator=(const PgnFilterBank&) = delete;
    PgnFilterBank(PgnFilterBank&& other) noexcept = default;
    PgnFilterBank& operator=(PgnFilterBank&& other) noexcept;
    ~PgnFilterBank();

    [[nodiscard]] bool add(const PgnFilter& filter);

    [[nodiscard]] PgnFilterCopyResult copy_filters_from(const PgnFilterBank& source);
    void clear();

    void clear_filters_keep_classifiers();
    [[nodiscard]] bool classifies(const can::Frame& frame) const;

    void reset_transport_contexts();

    void forget_transport(Pgn pgn, CanAddress endpoints);
    [[nodiscard]] bool empty() const {
        return head_ == nullptr;
    }

    [[nodiscard]] bool matches(const can::Frame& frame);

    [[nodiscard]] bool allocation_failed() const noexcept {
        return filter_allocation_failed_ || transport_allocation_failed_;
    }

  private:
    struct Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    struct Node {
        PgnFilter filter;
        OwnedNode next;
    };

    struct ContextKey {
        Pgn pgn;
        std::uint8_t source{};
        std::uint8_t destination{kBroadcastAddress};
    };
    struct Context;
    struct ContextDeleter {
        void operator()(Context* context) const;
    };
    using OwnedContext = std::unique_ptr<Context, ContextDeleter>;
    struct Context {
        ContextKey key;
        std::uint16_t total{};
        std::uint16_t received{};
        ObservedCtsWindow window;
        OwnedContext next;
    };

    [[nodiscard]] static bool target_matches(const PgnFilter& filter,
                                             std::uint8_t destination) noexcept;
    [[nodiscard]] bool match_direct(const CanIdFields& frame) const noexcept;
    [[nodiscard]] bool match_ack(const can::Frame& frame) const;
    [[nodiscard]] bool match_control(const can::Frame& frame);
    [[nodiscard]] bool track_announcement(const ControlFrame& frame);
    [[nodiscard]] bool match_announcement(const ControlFrame& frame);
    [[nodiscard]] bool match_abort(const ControlFrame& frame);
    void clear_eoma(const ControlFrame& frame);
    void observe_cts(const ControlFrame& frame);
    [[nodiscard]] bool match_data(const can::Frame& frame, const CanIdFields& id);
    [[nodiscard]] Context* find_context_by_addresses(ContextKey key);
    [[nodiscard]] Context* ensure_context(ContextKey key, std::uint16_t total);
    [[nodiscard]] static bool context_expects_sequence(const Context& context,
                                                       std::uint8_t sequence) noexcept;
    [[nodiscard]] bool endpoint_accepts_data(const CanIdFields& id) const noexcept;
    [[nodiscard]] bool endpoint_sequence_error(const CanIdFields& id,
                                               std::uint8_t sequence) const noexcept;
    void remove_endpoint_contexts(const CanIdFields& id);
    [[nodiscard]] bool advance_endpoint_contexts(const CanIdFields& id);
    void remove_contexts(ContextKey key, bool reverse_direction);
    [[nodiscard]] bool context_matches(const Context& context) const noexcept;
    void clear_contexts();

    static void clear_nodes(OwnedNode& head);
    [[nodiscard]] static bool classifies_chain(const Node* head, const CanIdFields& id);
    OwnedNode head_;
    OwnedNode retained_classifiers_;
    OwnedContext contexts_;
    PgnFilterAllocate allocate_{std::malloc};
    bool filter_allocation_failed_{};
    bool transport_allocation_failed_{};
};
}

#endif
