#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <limits>

namespace zr {
namespace sg {

/// Axis-aligned bounding box in local or world space.
struct BoundingBox {
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};
    bool valid{false};

    void include(const glm::vec3& point) {
        if (!valid) {
            min = point;
            max = point;
            valid = true;
            return;
        }
        min = glm::min(min, point);
        max = glm::max(max, point);
    }

    void include(const BoundingBox& other) {
        if (!other.valid) {
            return;
        }
        include(other.min);
        include(other.max);
    }

    glm::vec3 center() const {
        return (min + max) * 0.5f;
    }

    glm::vec3 extent() const {
        return max - min;
    }

    float radius() const {
        return valid ? glm::length(max - min) * 0.5f : 0.0f;
    }
};

/// Transform an AABB by an affine transform, re-fitting the enclosing AABB.
inline BoundingBox transform_bounding_box(const BoundingBox& bounds,
                                          const glm::mat4& transform) {
    BoundingBox out;
    if (!bounds.valid) {
        return out;
    }
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner(
            (i & 1) ? bounds.max.x : bounds.min.x,
            (i & 2) ? bounds.max.y : bounds.min.y,
            (i & 4) ? bounds.max.z : bounds.min.z);
        glm::vec4 transformed = transform * glm::vec4(corner, 1.0f);
        if (transformed.w != 0.0f && transformed.w != 1.0f) {
            transformed /= transformed.w;
        }
        out.include(glm::vec3(transformed));
    }
    return out;
}

}  // namespace sg
}  // namespace zr
