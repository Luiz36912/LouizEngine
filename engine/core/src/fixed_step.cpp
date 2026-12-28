#include <engine/core/fixed_step.h>

#include <stdexcept>

namespace eng {

FixedStep::FixedStep(uint32_t hz, uint32_t maxSteps) : step_(0), maxSteps_(maxSteps) {
    if (hz == 0 || maxSteps == 0) throw std::invalid_argument("FixedStep: hz e maxSteps devem ser positivos");
    step_ = Duration(1'000'000'000 / hz);
}

uint32_t FixedStep::advance(Duration elapsed) {
    accumulated_ += elapsed;
    const auto due = accumulated_ / step_;
    accumulated_ %= step_;
    return due > maxSteps_ ? maxSteps_ : static_cast<uint32_t>(due);
}

double FixedStep::alpha() const {
    return static_cast<double>(accumulated_.count()) / static_cast<double>(step_.count());
}

} // namespace eng
