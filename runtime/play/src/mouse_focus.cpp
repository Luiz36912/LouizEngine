#include "mouse_focus.h"

#include <utility>

namespace eng {

bool MouseFocus::update(Input& input, Now now) {
    bool& left = input.keys[static_cast<size_t>(Key::MouseLeft)];
    const bool escape = input.keys[static_cast<size_t>(Key::Escape)];
    const bool escaped = !std::exchange(escape_, escape) && escape;
    const bool clicked = !std::exchange(click_, left) && left;
    const bool closed = std::exchange(modal_, now.modal) && !now.modal;

    if (!now.wanted || closed) released_ = false;
    else if (!now.modal && !now.typing && !now.escapes && escaped) released_ = !released_;
    else if (released_ && !now.modal && !now.hovered && clicked) {
        released_ = false;
        swallowing_ = true;
    }
    if (!left) swallowing_ = false;
    if (swallowing_) left = false;
    return now.wanted && !now.modal && !released_;
}

} // namespace eng
