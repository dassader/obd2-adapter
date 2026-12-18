#include "settings.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "response_settings.hpp"
#include "transmit_settings.hpp"
#include "transport_settings.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
struct Toggle {
    std::string_view command;
    bool State::* field;
    bool value;
};

constexpr std::array kToggles{

    Toggle{.command = "STCSEGR0", .field = &State::receive_segmentation, .value = false},
    Toggle{.command = "STCSEGR1", .field = &State::receive_segmentation, .value = true},

    Toggle{.command = "STCSEGT0", .field = &State::transmit_segmentation, .value = false},
    Toggle{.command = "STCSEGT1", .field = &State::transmit_segmentation, .value = true},

    Toggle{.command = "ATCAF0", .field = &State::can_auto_format, .value = false},
    Toggle{.command = "ATCAF1", .field = &State::can_auto_format, .value = true},

    Toggle{.command = "ATCSM0", .field = &State::silent_monitoring, .value = false},
    Toggle{.command = "ATCSM1", .field = &State::silent_monitoring, .value = true},

    // The mixed TP2.0 policy permits STCMM0 while it blocks ATCSM1.
    Toggle{.command = "STCMM0", .field = &State::silent_monitoring, .value = true},
    Toggle{.command = "ATE0", .field = &State::echo, .value = false},
    Toggle{.command = "ATE1", .field = &State::echo, .value = true},

    Toggle{.command = "ATL0", .field = &State::linefeeds, .value = false},
    Toggle{.command = "ATL1", .field = &State::linefeeds, .value = true},

    Toggle{.command = "ATC0", .field = &State::confirm_transmit, .value = false},
    Toggle{.command = "ATC1", .field = &State::confirm_transmit, .value = true},

    Toggle{.command = "ATJE", .field = &State::j1939_at_data_order, .value = true},
    Toggle{.command = "ATJS", .field = &State::j1939_at_data_order, .value = false},

    Toggle{.command = "ATJHF0", .field = &State::j1939_header_formatting, .value = false},
    Toggle{.command = "ATJHF1", .field = &State::j1939_header_formatting, .value = true},

    Toggle{.command = "ATR0", .field = &State::response_wait, .value = false},
    Toggle{.command = "ATR1", .field = &State::response_wait, .value = true},

    Toggle{.command = "STBC0", .field = &State::batching, .value = false},
    Toggle{.command = "STBC1", .field = &State::batching, .value = true},
};
struct PresentationToggle {
    std::string_view command;
    bool Presentation::* field;
    bool value;
};
constexpr std::array kPresentationToggles{

    PresentationToggle{.command = "ATD0", .field = &Presentation::dlc, .value = false},
    PresentationToggle{.command = "ATD1", .field = &Presentation::dlc, .value = true},

    PresentationToggle{.command = "ATH0", .field = &Presentation::headers, .value = false},
    PresentationToggle{.command = "ATH1", .field = &Presentation::headers, .value = true},
    PresentationToggle{.command = "ATS0", .field = &Presentation::spaces, .value = false},
    PresentationToggle{.command = "ATS1", .field = &Presentation::spaces, .value = true},
};
struct FormatSetting {
    std::string_view command;
    BatchFormat format;
};
constexpr std::array kFormats{
    FormatSetting{.command = "STBCOF0", .format = BatchFormat::kVerbose},
    FormatSetting{.command = "STBCOF1", .format = BatchFormat::kSuppress},
    FormatSetting{.command = "STBCOF2", .format = BatchFormat::kCoalesce},
};
bool apply_toggle(std::string_view command, State& state) {
    const auto* const kMatch = std::ranges::find(kToggles, command, &Toggle::command);
    if (kMatch != kToggles.end()) {
        state.*(kMatch->field) = kMatch->value;
        return true;
    }
    const auto* const kPresentation =
        std::ranges::find(kPresentationToggles, command, &PresentationToggle::command);
    if (kPresentation != kPresentationToggles.end()) {
        state.presentation.*(kPresentation->field) = kPresentation->value;
        return true;
    }
    const auto* const kFormat = std::ranges::find(kFormats, command, &FormatSetting::command);
    if (kFormat == kFormats.end()) {
        return false;
    }
    state.batch_format = kFormat->format;
    return true;
}
}
std::optional<Execution> apply_setting(std::string_view command, State& state, Replies& replies) {
    if (const auto kResponse = apply_response_setting(command, state, replies)) {
        return kResponse;
    }
    if (const auto kTransmit = apply_transmit_setting(command, state, replies)) {
        return kTransmit;
    }
    if (const auto kTransport = apply_transport_setting(command, state, replies)) {
        return kTransport;
    }

    if (command != "ATAL" && command != "ATNL" && !apply_toggle(command, state)) {
        return std::nullopt;
    }
    return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}
