#ifndef OBD2_CMD_CORE_COMMAND_HPP
#define OBD2_CMD_CORE_COMMAND_HPP

#include "cmd_core/checked_text.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <string_view>

namespace obd2::cmd {

class Command {
  public:
    explicit Command(std::string_view original, TextAllocate allocate = std::malloc)
        : original_(original), canonical_(allocate) {
        const auto kCanonicalSize =
            original.size() - static_cast<std::size_t>(std::ranges::count(original, ' '));
        if (!canonical_.reserve(kCanonicalSize)) {
            valid_ = false;
            return;
        }
        for (const char kByte : original) {
            if (kByte != ' ' && !canonical_.append(uppercase(kByte))) {
                valid_ = false;
                break;
            }
        }
    }
    [[nodiscard]] bool valid() const {
        return valid_;
    }
    [[nodiscard]] std::string_view canonical() const {
        return valid_ ? canonical_.view() : std::string_view{};
    }
    [[nodiscard]] std::string_view original() const {
        return original_;
    }

  private:
    static char uppercase(char byte) {
        return byte >= 'a' && byte <= 'z' ? static_cast<char>(byte - 'a' + 'A') : byte;
    }
    std::string_view original_;
    CheckedText canonical_;
    bool valid_{true};
};

}

#endif
