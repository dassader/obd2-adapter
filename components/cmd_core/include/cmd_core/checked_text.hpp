#ifndef OBD2_CMD_CORE_CHECKED_TEXT_HPP
#define OBD2_CMD_CORE_CHECKED_TEXT_HPP
#include <array>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <span>
#include <string_view>
namespace obd2::cmd {

using TextAllocate = void* (*)(std::size_t);
class CheckedText final {
  public:
    explicit CheckedText(TextAllocate allocate = std::malloc)
        : allocate_(allocate == nullptr ? std::malloc : allocate) {}
    CheckedText(const CheckedText&) = delete;
    CheckedText& operator=(const CheckedText&) = delete;
    CheckedText(CheckedText&&) = delete;
    CheckedText& operator=(CheckedText&&) = delete;
    ~CheckedText() = default;
    [[nodiscard]] bool append(char byte);

    [[nodiscard]] bool assign(std::string_view text);
    [[nodiscard]] bool reserve(std::size_t required);
    void pop_back();

    void compact_ascii_uppercase();

    void clear() {
        size_ = 0;
    }
    void release();
    [[nodiscard]] std::string_view view() const;

  private:
    struct Deleter {
        void operator()(char* bytes) const;
    };
    using OwnedBytes = std::unique_ptr<char, Deleter>;
    [[nodiscard]] std::span<char> storage();
    static constexpr std::size_t kInlineCapacity = 128;
    std::array<char, kInlineCapacity> inline_{};
    OwnedBytes heap_;
    TextAllocate allocate_;
    std::size_t size_{};
    std::size_t capacity_{kInlineCapacity};
};
}
#endif
