/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "Object3d.hpp"
#include <cmath>

struct GizmoFrame {
    nifly::Vector3 x{1,0,0}, y{0,1,0}, z{0,0,1};
    nifly::Vector3 ToLocal(const nifly::Vector3& v) const { return {v.dot(x), v.dot(y), v.dot(z)}; }
    nifly::Vector3 ToModel(const nifly::Vector3& v) const { return x*v.x + y*v.y + z*v.z; }
};

inline nifly::Vector3 TransformOriginPoint(const nifly::Vector3& model, const nifly::Vector3& center,
                                         const GizmoFrame& frame, const nifly::Matrix4& xform, bool aligned,
                                         bool mirroredRegion, bool mirror, float planeX, bool fromRight) {
    auto apply = [&](const nifly::Vector3& point) {
        auto offset = point - center;
        if (aligned)
            offset = frame.ToLocal(offset);
        if (mirroredRegion)
            offset.x = -offset.x;
        auto transformed = xform * offset;
        if (mirroredRegion)
            transformed.x = -transformed.x;
        return center + (aligned ? frame.ToModel(transformed) : transformed);
    };
    if (!mirror)
        return apply(model);

    auto reflect = [planeX](nifly::Vector3 point) {
        point.x = 2.0f * planeX - point.x;
        return point;
    };
    const float side = model.x - planeX;
    // A seam vertex may tie between regions. Reflect the winning transform
    // about the model plane so its lateral motion cancels in either order.
    if (std::fabs(side) <= nifly::EPSILON)
        return (apply(model) + reflect(apply(reflect(model)))) * 0.5f;

    // A centered anchor owns both halves, including when its frame is tilted.
    if (std::fabs(center.x - planeX) <= nifly::EPSILON && (side > 0) != fromRight)
        return reflect(apply(reflect(model)));
    return apply(model);
}
