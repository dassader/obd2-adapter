#include "schedule_query.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "command_reply.hpp"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "lin_runtime/runtime.hpp"
#include "parse_frame.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace obd2::lin {
namespace {
bool field(cmd::Replies& replies, std::string_view label, std::uint64_t value) {
    cmd::FrameText text;
    text.append(label);
    decimal(text, value);
    return replies.line(text.view());
}
void append_result(cmd::FrameText& text, const PollResult& result) {
    if (result.status != Result::kOk || result.frame.publish) {
        text.append(message(result.status));
        return;
    }
    for (const auto kByte : payload_bytes(result.frame)) {
        text.hex(kByte, cmd::HexWidth::kByte);
    }
}
cmd::Execution one(Runtime& port, cmd::Replies& replies) {
    const auto kResult = port.pop_poll();
    if (!kResult) {
        return reply(replies, "NO DATA");
    }
    cmd::FrameText text;
    if (kResult->status != Result::kOverflow) {
        text.hex(kResult->frame.id, cmd::HexWidth::kByte);
        text.character(',');
    }
    append_result(text, *kResult);
    return data(replies, text);
}
bool batch_row(cmd::Replies& replies, const PollResult& item) {
    cmd::FrameText text;
    decimal(text, item.start_us);
    text.character(',');
    text.hex(item.frame.id, cmd::HexWidth::kByte);
    text.append(item.frame.publish ? ",W," : ",R,");
    append_result(text, item);
    return replies.line(text.view());
}
bool list_row(cmd::Replies& replies, const Poll& slot) {
    cmd::FrameText text;
    decimal(text, slot.period_ms);
    text.character(',');
    text.hex(slot.frame.id, cmd::HexWidth::kByte);
    text.character(',');
    decimal(text, slot.frame.length);
    text.append(slot.frame.classic ? ",C" : ",E");
    if (slot.frame.publish || slot.phase_ms.has_value()) {
        text.append(slot.frame.publish ? ",W" : ",R");
    }
    if (slot.phase_ms.has_value()) {
        text.character(',');
        decimal(text, *slot.phase_ms);
    }
    return replies.line(text.view());
}
}
cmd::Execution list_polls(Runtime& port, cmd::Replies& replies) {
    bool written = replies.begin_data() && replies.line(port.polling() ? "RUNNING" : "STOPPED");
    for (std::uint8_t id = 0; id <= kResponse && written; ++id) {
        const auto kSlot = port.poll_for(id);
        if (kSlot.period_ms != 0) {
            written = list_row(replies, kSlot);
        }
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = written};
}
cmd::Execution read_results(Runtime& port, std::string_view args, cmd::Replies& replies) {
    if (args.empty()) {
        return one(port, replies);
    }
    const auto kLimit = cmd::decimal_number(args);
    if (!kLimit || *kLimit == 0 || *kLimit > kBatchLimit) {
        return reply(replies, "?");
    }
    PollBatch batch{};
    port.drain_polls(batch, *kLimit);
    bool written = replies.begin_data() && field(replies, "LOST,", batch.lost);
    for (const auto& item : std::span{batch.items}.first(batch.size)) {
        written = written && batch_row(replies, item);
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = written};
}
cmd::Execution read_stats(Runtime& port, std::string_view args, cmd::Replies& replies) {
    const auto kId = identifier(args);
    if (!kId || port.poll_for(*kId).period_ms == 0) {
        return reply(replies, "?");
    }
    const auto kStats = port.poll_stats(*kId);
    const bool kWritten = replies.begin_data() && field(replies, "STARTED,", kStats.started) &&
                          field(replies, "OK,", kStats.succeeded) &&
                          field(replies, "SKIPPED,", kStats.skipped) &&
                          field(replies, "MAX_LATE_US,", kStats.max_late_us);
    return {.kind = cmd::ReplyKind::kData, .delivered = kWritten};
}
}
