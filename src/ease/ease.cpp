#include "ease/ease.h"

#include <cmath>

namespace ease {

float settle(float value, float target, float half_life, float seconds) {
    if (half_life <= 0.0F) {
        return target;
    }
    return target + ((value - target) * std::exp2(-seconds / half_life));
}

} // namespace ease
