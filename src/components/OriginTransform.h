/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "Object3d.hpp"
#include <algorithm>
#include <cmath>

struct GizmoFrame {
    nifly::Vector3 x{1,0,0}, y{0,1,0}, z{0,0,1};
    // Projecting global X reverses the tangent under X reflection.
    // Projecting global Y instead reverses the bitangent.
    bool tangentFromY = false;
    void MirrorLocal(nifly::Vector3& v) const {
        if (tangentFromY)
            v.y = -v.y;
        else
            v.x = -v.x;
    }
    nifly::Vector3 ToLocal(const nifly::Vector3& v) const { return {v.dot(x), v.dot(y), v.dot(z)}; }
    nifly::Vector3 ToModel(const nifly::Vector3& v) const { return x*v.x + y*v.y + z*v.z; }
};

inline GizmoFrame FrameFromNormal(nifly::Vector3 normal) {
    GizmoFrame frame;
    if (normal.length() <= nifly::EPSILON)
        return frame;
    frame.z = normal / normal.length();
    // Avoid subtracting nearly equal vectors when the normal approaches X.
    auto bitangent = frame.z.cross(frame.x);
    frame.tangentFromY = bitangent.length() < 0.001f;
    if (frame.tangentFromY)
        bitangent = frame.z.cross(frame.y);
    frame.y = bitangent / bitangent.length();
    frame.x = frame.y.cross(frame.z);
    return frame;
}

inline nifly::Vector3 TransformOriginPoint(const nifly::Vector3& model, const nifly::Vector3& center,
                                         const GizmoFrame& frame, const nifly::Matrix4& xform, bool aligned,
                                         bool mirroredRegion, bool mirror, float planeX, bool fromRight) {
    auto apply = [&](const nifly::Vector3& point) {
        auto offset = point - center;
        if (aligned)
            offset = frame.ToLocal(offset);
        if (mirroredRegion)
            frame.MirrorLocal(offset);
        auto transformed = xform * offset;
        if (mirroredRegion)
            frame.MirrorLocal(transformed);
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

// Measure against the projected ring edge, including its endpoints.
inline float OriginSegmentDistance(nifly::Vector2 point, nifly::Vector2 start, nifly::Vector2 end) {
    const auto edge = end - start;
    const auto offset = point - start;
    const float length2 = edge.u * edge.u + edge.v * edge.v;
    const float t = length2 > 0 ? std::clamp((offset.u * edge.u + offset.v * edge.v) / length2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(offset.u - t * edge.u, offset.v - t * edge.v);
}
