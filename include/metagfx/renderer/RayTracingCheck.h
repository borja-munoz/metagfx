// ============================================================================
// include/metagfx/renderer/RayTracingCheck.h
// Traces the same rays on the GPU and the CPU and counts the differences
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/math/Ray.h"

#include <functional>
#include <string>
#include <vector>

namespace metagfx {

class RayTracingScene;
class SceneBVH;

namespace rhi {
class CommandBuffer;
class GraphicsDevice;
}

struct RayTracingComparison {
    uint64 rays = 0;
    uint64 hits = 0;  // On the CPU

    uint64 hitOrMiss = 0;      // Only one of the two hit something
    uint64 sameDistance = 0;   // Another triangle, but as far away. Expected at edges and overlaps.
    uint64 otherDistance = 0;  // Hits at clearly different distances
    uint64 side = 0;           // The same triangle, but its other side
    uint64 anyHit = 0;         // traceAny() disagrees with traceClosest()

    uint64 shadow = 0;         // Only one of the two was blocked, as a shadow ray

    // Of all rays, waiting included
    float cpuMs = 0.0f;  // On all threads
    float closestMs = 0.0f;
    float anyMs = 0.0f;
    float shadowMs = 0.0f;

    std::string ToString() const;
};

// scene must hold what bvh does now. Waits for the GPU, so it must not be called while
// recording a frame. Returns false if the GPU could not trace. before adds commands in front of the rays,
// each time they are traced.
bool CompareWithCPU(const Ref<rhi::GraphicsDevice>& device, const RayTracingScene& scene, const SceneBVH& bvh,
                    const std::vector<Ray>& rays, RayTracingComparison& result,
                    const std::function<void(rhi::CommandBuffer&)>& before = {});

} // namespace metagfx
