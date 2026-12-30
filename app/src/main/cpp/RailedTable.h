#pragma once
#include "Surface.h"
#include "XrMath.h"
#include <optional>
#include <vector>

struct Triangle {
    XrVector3f a, b, c;
    float up;  // the y of its normal
};

// Looks for raised rails all around a level surface, as on a pool or snooker table. If there are some, this returns
// a surface that covers the whole table up to their outside, at the height of their top. The level surface can be all
// of the cloth, a part of it, or the cloth together with some of the rails, because the headset's mesh blurs such small steps.
// The floor is the height of the lowest thing around.
std::optional<Surface> findRails(const Surface& level, const std::vector<Triangle>& room, float floor);
