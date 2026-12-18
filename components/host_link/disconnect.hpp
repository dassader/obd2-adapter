#ifndef OBD2_HOST_DISCONNECT_HPP
#define OBD2_HOST_DISCONNECT_HPP

#include "esp_err.h"
#include "esp_http_server.h"

#include <cstdint>

namespace obd2::link::detail {
[[nodiscard]] esp_err_t disconnect_page(httpd_req_t* request);
[[nodiscard]] std::uint32_t recovery_ticket(httpd_req_t* request);
}
#endif
