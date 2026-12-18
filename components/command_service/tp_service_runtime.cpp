#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tp20_core/engine.hpp"
#include "tp_service_internal.hpp"

#include <portmacro.h>
#include <string_view>
namespace obd2::tp_service_detail {
void TpService::run(void* owner) {
    static_cast<TpService*>(owner)->loop();
}
void TpService::wake(void* owner) {
    auto& service = *static_cast<TpService*>(owner);
    if (service.active_.load()) {
        xTaskNotifyGive(service.worker_);
    }
}
void TpService::service_requests(WorkerState& state) {
    if (consumed_.exchange(false)) {
        engine_->acknowledge_reply();
        state.published = false;
    }
    if (detach_requested_.exchange(false)) {
        engine_->detach();
        state.published = false;
        state.detaching = true;
        xQueueReset(requests_);
        xQueueReset(replies_);
    }
    if (cancelled_.exchange(false)) {
        engine_->cancel();
    }
    std::string_view command;
    if (!state.published && !state.detaching && xQueueReceive(requests_, &command, 0) == pdTRUE) {
        engine_->poll();
        static_cast<void>(engine_->submit(command));
    }
}
void TpService::publish_reply(WorkerState& state) {
    if (!engine_->reply_ready() || state.published) {
        return;
    }
    const auto kReply = engine_->reply();
    if (state.detaching) {
        engine_->acknowledge_reply();
        engine_->new_owner(binding_changed_.exchange(false));
        state.detaching = false;
        detaching_ = false;
        return;
    }
    static_cast<void>(xQueueSend(replies_, &kReply, 0));
    state.published = true;
}
void TpService::loop() {
    WorkerState state;
    for (;;) {
        static_cast<void>(ulTaskNotifyTake(pdTRUE, portMAX_DELAY));
        service_requests(state);
        engine_->poll();
        publish_reply(state);
        has_contexts_ = engine_->channel_observation() != 0;
        active_ = engine_->owns_bus() || state.published || state.detaching;
    }
}
}
