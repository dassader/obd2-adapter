#ifndef OBD2_CMD_CORE_REPLIES_HPP
#define OBD2_CMD_CORE_REPLIES_HPP

#include "can_core/cancellation.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/state.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace obd2::cmd {

enum class HexLineStatus : std::uint8_t { kComplete, kDataError };

enum class HexLineResult : std::uint8_t { kWritten, kCancelled, kFailed };

enum class ReplyKind : std::uint8_t { kOk, kData, kNoData, kError };

struct HexLineOptions {
    bool spaces{false};
    can::Cancellation* cancellation{nullptr};
    std::string_view prefix;
    HexLineStatus status{HexLineStatus::kComplete};
};

struct ReplyBatch {
    bool enabled{false};
    BatchFormat format{BatchFormat::kVerbose};
    bool previous_ok{false};
};

class Replies {
  public:
    Replies(Output& output, const State& state, ReplyBatch batch = {})
        : output_(&output), state_(&state), batched_(batch.enabled), format_(batch.format),
          previous_ok_(batch.previous_ok) {}
    [[nodiscard]] bool write(ReplyKind kind, std::string_view text);

    [[nodiscard]] bool begin_data();
    [[nodiscard]] bool line(std::string_view text) const;

    [[nodiscard]] HexLineResult hex_line(std::span<const std::uint8_t> bytes,
                                         const HexLineOptions& options) const;
    [[nodiscard]] bool decimal(std::uint32_t value);
    [[nodiscard]] bool finish() const;
    [[nodiscard]] bool previous_ok() const noexcept {
        return previous_ok_;
    }

  private:
    [[nodiscard]] HexLineResult finish_hex_line(bool was_cancelled, bool wrote_output) const;
    [[nodiscard]] bool ending() const;
    [[nodiscard]] bool separator() const;
    Output* output_;
    const State* state_;
    bool batched_;
    BatchFormat format_;
    bool printed_{false};
    bool previous_ok_{false};
    bool previous_linefeeds_{false};
};
}

#endif
