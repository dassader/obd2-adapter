#ifndef OBD2_CAN_CORE_CANCELLATION_HPP
#define OBD2_CAN_CORE_CANCELLATION_HPP
namespace obd2::can {

class Cancellation {
  public:
    Cancellation() = default;
    Cancellation(const Cancellation&) = delete;
    Cancellation& operator=(const Cancellation&) = delete;
    Cancellation(Cancellation&&) = delete;
    Cancellation& operator=(Cancellation&&) = delete;
    virtual ~Cancellation() = default;
    [[nodiscard]] virtual bool stop_requested() = 0;
};
}
#endif
