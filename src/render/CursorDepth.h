/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#pragma once

#include "Object3d.hpp"
#include <limits>

class CursorDepth {
    float nearest = std::numeric_limits<float>::infinity();

public:
    // Compare model-space intersections before snapping to a vertex.
    bool Accept(const nifly::Vector3& rayOrigin, const nifly::Vector3& intersection) {
        const float distance = intersection.DistanceTo(rayOrigin);
        if (distance > nearest)
            return false;
        nearest = distance;
        return true;
    }
};
