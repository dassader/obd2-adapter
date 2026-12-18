#include "transmit_settings.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {

constexpr std::size_t kFractionDigits = 3;
constexpr std::uint32_t kDecimalBase = 10;
constexpr std::uint32_t kMicrosPerMillisecond = 1000;
constexpr std::uint32_t kMaximumSeparationUs = 127000;
std::optional<std::uint32_t> separation_us(std::string_view text) {
    const auto kDot = text.find('.');
    const auto kWhole = text.substr(0, kDot);
    const auto kFraction =
        kDot == std::string_view::npos ? std::string_view{} : text.substr(kDot + 1);
    if ((kWhole.empty() && kFraction.empty()) || kFraction.size() > kFractionDigits) {
        return std::nullopt;
    }
    const auto kMillis = kWhole.empty() ? std::optional<std::uint32_t>{0} : decimal_number(kWhole);
    auto fractional =
        kFraction.empty() ? std::optional<std::uint32_t>{0} : decimal_number(kFraction);
    if (!kMillis || !fractional || *kMillis > kMaximumSeparationUs / kMicrosPerMillisecond) {
        return std::nullopt;
    }
    for (auto digits = kFraction.size(); digits < kFractionDigits; ++digits) {
        *fractional *= kDecimalBase;
    }
    const auto kMicros = (*kMillis * kMicrosPerMillisecond) + *fractional;
    return kMicros <= kMaximumSeparationUs ? std::optional{kMicros} : std::nullopt;
}
}
std::optional<Execution> apply_transmit_setting(std::string_view command, State& state,
                                                Replies& replies) {
    constexpr std::string_view kPrefix = "STCSTM";
    if (!command.starts_with(kPrefix)) {
        return std::nullopt;
    }
    const auto kSeparation = separation_us(command.substr(kPrefix.size()));
    if (!kSeparation) {
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "?")};
    }
    state.separation_time_us = kSeparation;
    return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}
