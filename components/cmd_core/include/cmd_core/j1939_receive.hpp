#ifndef OBD2_CMD_CORE_J1939_RECEIVE_HPP
#define OBD2_CMD_CORE_J1939_RECEIVE_HPP

#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>

namespace obd2::j1939 {

class ResponseReceiver final {
  public:
    struct SessionKey {
        std::uint8_t peer{};
        std::uint8_t destination{};
    };
    struct MessageView {
        CanIdFields id;
        std::span<const std::uint8_t> bytes;
    };
    struct TransportResponse {
        can::Frame frame;
        std::uint8_t peer{};
        std::uint8_t destination{};
    };

    struct Options {
        ReceiveTiming timing{};
        bool passive{false};
        bool controls_enabled{true};
    };
    ResponseReceiver(std::uint8_t local_address, Options options,
                     ReceiveAllocate allocate = std::malloc);
    ResponseReceiver(const ResponseReceiver&) = delete;
    ResponseReceiver& operator=(const ResponseReceiver&) = delete;
    ResponseReceiver(ResponseReceiver&&) = delete;
    ResponseReceiver& operator=(ResponseReceiver&&) = delete;
    ~ResponseReceiver();

    [[nodiscard]] ReceiveEvent observe(const can::Frame& frame, std::uint64_t arrival_us);

    [[nodiscard]] ReceiveEvent observe_existing(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] std::optional<TransportResponse> take_response();
    void confirmed(SessionKey key, std::uint64_t at_us);

    [[nodiscard]] bool expire(std::uint64_t now_us);

    template <typename Observer>
    [[nodiscard]] bool expire(std::uint64_t now_us, Observer on_expired);
    void cancel_all(std::uint8_t abort_reason, std::uint64_t at_us);
    [[nodiscard]] bool active() const;
    [[nodiscard]] bool session_occupied(SessionKey key) const;

    [[nodiscard]] std::optional<std::uint64_t> next_deadline_us() const;

    [[nodiscard]] std::optional<MessageView> message(SessionKey key) const;
    [[nodiscard]] std::span<const std::uint8_t> payload(SessionKey key) const;
    [[nodiscard]] bool release(SessionKey key);
    void release_completed();

    void clear();

  private:
    struct Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    struct Node {
        Node(SessionKey key, ReceiveOptions options, ReceiveAllocate allocate);
        Node(const Node&) = delete;
        Node& operator=(const Node&) = delete;
        Node(Node&&) = delete;
        Node& operator=(Node&&) = delete;
        ~Node() = default;

      private:
        friend class ResponseReceiver;
        std::uint8_t peer_{};
        std::uint8_t destination_{};
        ReceiveSession session_;
        OwnedNode next_;
    };

    [[nodiscard]] bool announcement_addressed(const ControlFrame& control) const noexcept;
    [[nodiscard]] const Node* find(SessionKey key) const;
    [[nodiscard]] SessionKey observation_key(const CanIdFields& id,
                                             const std::optional<ControlFrame>& control) const;
    [[nodiscard]] Node* find(SessionKey key);
    [[nodiscard]] Node* ensure(SessionKey key);

    std::uint8_t local_address_{};
    ReceiveTiming timing_{};
    ReceiveAllocate allocate_{std::malloc};
    bool passive_{};
    bool controls_enabled_{true};
    OwnedNode head_;
};
template <typename Observer>
bool ResponseReceiver::expire(std::uint64_t now_us, Observer on_expired) {
    bool expired = false;
    for (Node* node = head_.get(); node != nullptr; node = node->next_.get()) {
        if (node->session_.expire(now_us) != ReceiveEvent::kIgnored) {
            on_expired(SessionKey{.peer = node->peer_, .destination = node->destination_},
                       node->session_.pgn());
            expired = true;
        }
    }
    return expired;
}
}

#endif
