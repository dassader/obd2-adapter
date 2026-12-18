#ifndef OBD2_CMD_CORE_OUTPUT_HPP
#define OBD2_CMD_CORE_OUTPUT_HPP

#include <span>
#include <string_view>

namespace obd2::cmd {

class Output {
  public:
    Output() = default;
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    Output(Output&&) = delete;
    Output& operator=(Output&&) = delete;
    virtual ~Output() = default;

    [[nodiscard]] virtual bool write(std::span<const char> bytes) = 0;

    [[nodiscard]] virtual bool flush() {
        return true;
    }
};

inline bool write_text(Output& output, std::string_view text) {
    return output.write(std::span{text.data(), text.size()});
}

}

#endif
