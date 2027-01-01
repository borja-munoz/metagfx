// ============================================================================
// tests/RayTracingTests.cpp
// Ray tracing on every backend of the build, compared with the CPU
// ============================================================================
#include "GPUTest.h"
#include "TestGeometry.h"

#include "metagfx/renderer/RayTracingCheck.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/rhi/AccelerationStructure.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/scene/SceneBVH.h"

#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>

using namespace metagfx;
using namespace metagfx::test;

namespace {

// From everywhere in all directions, some parallel to an axis and some with limits
std::vector<Ray> MakeRays(Random& random, int count, float size) {
    std::vector<Ray> rays;
    for (int i = 0; i < count; ++i) {
        glm::vec3 direction = random.Vec3(-1.0f, 1.0f);
        if (i % 8 == 0) direction[i / 8 % 3] = 0.0f;
        if (i % 32 == 0) direction[(i / 8 + 1) % 3] = 0.0f;
        const bool limits = i % 4 == 1;
        rays.push_back(MakeRay(random.Vec3(-size, size), direction, limits ? 0.5f : 0.0f,
                               limits ? 2.0f : std::numeric_limits<float>::infinity()));
    }
    return rays;
}

// Rounding may differ where a ray passes an edge, so a few rays can
void CheckSame(const Ref<rhi::GraphicsDevice>& device, const RayTracingScene& scene, const SceneBVH& bvh,
               const std::vector<Ray>& rays, uint64 allowed, const std::function<void(rhi::CommandBuffer&)>& before = {}) {
    RayTracingComparison result;
    CHECK(CompareWithCPU(device, scene, bvh, rays, result, before));
    CHECK(result.rays == rays.size());
    CHECK(result.hits > rays.size() / 20 && result.hits < rays.size());
    CHECK(result.hitOrMiss <= allowed);
    CHECK(result.otherDistance <= allowed);
    CHECK(result.side <= allowed);
    CHECK(result.anyHit <= allowed);
    CHECK(result.shadow <= allowed);
    if (result.hitOrMiss + result.otherDistance + result.side + result.anyHit + result.shadow > 0) {
        std::cout << result.ToString() << "\n";
    }
}

bool HasHardware(const Ref<rhi::GraphicsDevice>& device) {
    return device->GetDeviceInfo().rayTracing == rhi::RayTracingSupport::Hardware;
}

HardwareRayTracingScene::MeshBuffers MakeBuffers(rhi::GraphicsDevice& device, const Geometry& geometry) {
    HardwareRayTracingScene::MeshBuffers buffers;
    if (geometry.indices.empty()) return buffers;
    rhi::BufferDesc desc{};
    desc.usage = rhi::BufferUsage::AccelerationStructureInput;
    desc.memoryUsage = rhi::MemoryUsage::CPUToGPU;
    desc.size = geometry.vertices.size() * sizeof(Vertex);
    buffers.vertices = device.CreateBuffer(desc);
    buffers.vertices->CopyData(geometry.vertices.data(), desc.size);
    buffers.vertexCount = static_cast<uint32>(geometry.vertices.size());
    desc.size = geometry.indices.size() * sizeof(uint32);
    buffers.indices = device.CreateBuffer(desc);
    buffers.indices->CopyData(geometry.indices.data(), desc.size);
    buffers.indexCount = static_cast<uint32>(geometry.indices.size());
    return buffers;
}

// The same model on the CPU and on every path of the device
struct Scenes {
    Ref<rhi::GraphicsDevice> device;
    SceneBVH bvh;
    std::unique_ptr<ComputeRayTracingScene> compute;
    std::unique_ptr<HardwareRayTracingScene> hardware;

    // Shadow rays pass through the meshes from firstTransparent on
    Scenes(const Ref<rhi::GraphicsDevice>& device, const std::vector<const Geometry*>& geometries,
           size_t firstTransparent = SIZE_MAX) : device(device) {
        std::vector<SceneBVH::MeshView> views;
        std::vector<HardwareRayTracingScene::MeshBuffers> buffers;
        for (const Geometry* geometry : geometries) {
            const bool blocksLight = views.size() < firstTransparent;
            views.push_back({ geometry->vertices, geometry->indices, blocksLight });
            buffers.push_back(MakeBuffers(*device, *geometry));
            buffers.back().blocksLight = blocksLight;
        }
        bvh.Build(views);
        compute = ComputeRayTracingScene::Create(device, bvh);
        hardware = HardwareRayTracingScene::Create(device, buffers);
        CHECK(compute && compute->GetPath() == rhi::RayTracingSupport::Compute && compute->GetMemory() > 0);
        CHECK((hardware != nullptr) == HasHardware(device));
        CHECK(!hardware || (hardware->GetPath() == rhi::RayTracingSupport::Hardware && hardware->GetMemory() > 0));
    }

    void SetTransforms(const std::vector<glm::mat4>& transforms) {
        bvh.SetTransforms(transforms);
        CHECK(compute && compute->SetInstances(bvh));
        CHECK(!hardware || hardware->SetTransforms(transforms));
    }

    std::vector<const RayTracingScene*> All() const {
        std::vector<const RayTracingScene*> all;
        if (compute) all.push_back(compute.get());
        if (hardware) all.push_back(hardware.get());
        return all;
    }

    void Check(const std::vector<Ray>& rays, uint64 allowed) const {
        for (const RayTracingScene* scene : All()) CheckSame(device, *scene, bvh, rays, allowed);
    }
};

// For structures that the test builds itself
class ManualScene : public RayTracingScene {
public:
    explicit ManualScene(Ref<rhi::AccelerationStructure> top) : m_Top(std::move(top)) {}
    rhi::RayTracingSupport GetPath() const override { return rhi::RayTracingSupport::Hardware; }
    std::vector<rhi::DescriptorBindingDesc> GetBindings(rhi::ShaderStage, uint32) const override {
        return { { 0, rhi::DescriptorType::AccelerationStructure, rhi::ShaderStage::Compute, nullptr, nullptr, nullptr,
                   m_Top } };
    }
    uint64 GetMemory() const override { return m_Top->GetSize(); }

private:
    Ref<rhi::AccelerationStructure> m_Top;
};

} // namespace

GPU_TEST(RayTracing) {
    Random random;
    const Geometry soup = TriangleSoup(random, 3000, 0.2f), grid = Grid(random, 30, 0.2f), empty,
                   sphere = Sphere(24, 48), thin = LongThin(random, 500), one = TriangleSoup(random, 1, 1.0f);
    Scenes scenes(device, { &soup, &empty, &grid, &sphere, &thin, &one });
    scenes.Check(MakeRays(random, 50000, 2.0f), 5);

    // More copies, rotated, stretched and mirrored
    std::vector<glm::mat4> transforms;
    for (int i = 0; i < 40; ++i) {
        glm::mat4 transform = glm::translate(glm::mat4(1.0f), random.Vec3(-8.0f, 8.0f));
        transform = glm::rotate(transform, random.Float(0.0f, 6.0f), glm::normalize(random.Vec3(0.1f, 1.0f)));
        transforms.push_back(glm::scale(transform, random.Vec3(0.3f, 2.0f) * glm::vec3(i % 3 == 0 ? -1.0f : 1.0f, 1.0f, 1.0f)));
    }
    transforms[5] = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, 0.0f, 1.0f));  // Left out
    scenes.SetTransforms(transforms);
    scenes.Check(MakeRays(random, 50000, 10.0f), 5);

    // Fewer again
    scenes.SetTransforms({ transforms[3] });
    const glm::vec3 center(transforms[3][3]);
    std::vector<Ray> rays = MakeRays(random, 20000, 3.0f);
    for (Ray& ray : rays) ray.origin += center;
    scenes.Check(rays, 5);
}

// Glass and lamps are hit like any other mesh, but do not stop shadow rays
GPU_TEST(RayTracingShadow) {
    Random random;
    const Geometry soup = TriangleSoup(random, 1000, 0.2f), sphere = Sphere(24, 48), inner = TriangleSoup(random, 1000, 0.1f);
    const std::vector<Ray> rays = MakeRays(random, 50000, 2.0f);
    Scenes scenes(device, { &soup, &sphere, &inner }, 1);
    const auto countShadowed = [&] {
        return std::count_if(rays.begin(), rays.end(), [&](const Ray& ray) { return scenes.bvh.Shadowed(ray); });
    };
    const auto countOccluded = [&] {
        return std::count_if(rays.begin(), rays.end(), [&](const Ray& ray) { return scenes.bvh.Occluded(ray); });
    };
    CHECK(countShadowed() > 1000 && countShadowed() < countOccluded() - 1000);
    scenes.Check(rays, 5);

    std::vector<glm::mat4> transforms;
    for (int i = 0; i < 9; ++i) transforms.push_back(glm::translate(glm::mat4(1.0f), random.Vec3(-2.0f, 2.0f)));
    scenes.SetTransforms(transforms);
    CHECK(countShadowed() < countOccluded() - 1000);
    scenes.Check(rays, 5);

    // Nothing blocks light
    const Scenes glass(device, { &soup, &sphere }, 0);
    CHECK(std::none_of(rays.begin(), rays.end(), [&](const Ray& ray) { return glass.bvh.Shadowed(ray); }));
    glass.Check(rays, 5);
}

// No ray may leave a closed mesh between its triangles
GPU_TEST(RayTracingWatertight) {
    Random random;
    const Geometry sphere = Sphere(24, 48);
    const Scenes scenes(device, { &sphere });

    // Half of them at vertices and midpoints of edges
    std::vector<Ray> rays;
    for (int i = 0; i < 100000; ++i) {
        const glm::vec3 origin = random.Vec3(-0.4f, 0.4f);
        const size_t first = static_cast<size_t>(i) % sphere.vertices.size(), next = first % 3 == 2 ? first - 2 : first + 1;
        const glm::vec3 a = sphere.vertices[first].position, b = sphere.vertices[next].position;
        const glm::vec3 targets[] = { a, 0.5f * (a + b), random.Vec3(-1.0f, 1.0f), random.Vec3(-1.0f, 1.0f) };
        rays.push_back(MakeRay(origin, targets[i % 4] - origin));
    }
    for (const RayTracingScene* scene : scenes.All()) {
        RayTracingComparison result;
        CHECK(CompareWithCPU(device, *scene, scenes.bvh, rays, result));
        CHECK(result.hits == rays.size());
        CHECK(result.hitOrMiss == 0);
        CHECK(result.anyHit == 0);
    }
}

// Both levels are built, several times, in the command buffer that traces them. Nothing waits in
// between, and the test does not keep what the GPU still needs.
GPU_TEST(RayTracingBuildAndTrace) {
    if (!HasHardware(device)) return;
    Random random;
    const Geometry soup = TriangleSoup(random, 2000, 0.2f);

    rhi::AccelerationStructureDesc topDesc;
    topDesc.level = rhi::AccelerationStructureLevel::Top;
    topDesc.maxInstanceCount = 3;
    const auto top = device->CreateAccelerationStructure(topDesc);
    CHECK(top != nullptr);
    if (!top) return;

    std::vector<glm::mat4> transforms;
    for (int i = 0; i < 3; ++i) transforms.push_back(glm::translate(glm::mat4(1.0f), random.Vec3(-1.0f, 1.0f)));
    SceneBVH bvh;
    bvh.Build({ { soup.vertices, soup.indices } }, transforms);

    CheckSame(device, ManualScene(top), bvh, MakeRays(random, 20000, 2.0f), 5, [&](rhi::CommandBuffer& cmd) {
        const auto buffers = MakeBuffers(*device, soup);
        rhi::AccelerationStructureDesc desc;
        desc.geometries = { { buffers.vertices, 0, sizeof(Vertex), buffers.vertexCount,
                              buffers.indices, 0, buffers.indexCount } };
        const auto bottom = device->CreateAccelerationStructure(desc);
        std::vector<rhi::AccelerationStructureInstance> instances;
        for (uint32 i = 0; i < transforms.size(); ++i) instances.push_back({ transforms[i], bottom, i });
        cmd.BuildAccelerationStructure(bottom);
        cmd.BuildAccelerationStructure(top, instances);
    });
}

// Moved vertices and instances, without building again
GPU_TEST(RayTracingUpdate) {
    if (!HasHardware(device)) return;
    Random random;
    Geometry grid = Grid(random, 40, 0.1f);
    const auto buffers = MakeBuffers(*device, grid);

    rhi::AccelerationStructureDesc desc;
    desc.flags = rhi::AccelerationStructureFlags::PreferFastTrace | rhi::AccelerationStructureFlags::AllowUpdate;
    desc.geometries = { { buffers.vertices, 0, sizeof(Vertex), buffers.vertexCount,
                          buffers.indices, 0, buffers.indexCount } };
    const auto bottom = device->CreateAccelerationStructure(desc);
    desc.level = rhi::AccelerationStructureLevel::Top;
    desc.geometries.clear();
    desc.maxInstanceCount = 2;
    const auto top = device->CreateAccelerationStructure(desc);
    CHECK(bottom && top);
    if (!bottom || !top) return;

    std::vector<rhi::AccelerationStructureInstance> instances(2);
    std::vector<glm::mat4> transforms(2);
    SceneBVH bvh;
    for (int step = 0; step < 3; ++step) {
        for (Vertex& vertex : grid.vertices) vertex.position.y += random.Float(-0.1f, 0.1f);
        buffers.vertices->CopyData(grid.vertices.data(), grid.vertices.size() * sizeof(Vertex));
        for (uint32 i = 0; i < 2; ++i) {
            transforms[i] = glm::translate(glm::mat4(1.0f), random.Vec3(-1.0f, 1.0f));
            instances[i].transform = transforms[i];
            instances[i].bottomLevel = bottom;
            instances[i].customIndex = i;
        }
        // Together, since the second one needs the result of the first
        auto cmd = device->CreateCommandBuffer();
        cmd->Begin();
        if (step == 0) {
            cmd->BuildAccelerationStructure(bottom);
            cmd->BuildAccelerationStructure(top, instances);
        } else {
            cmd->UpdateAccelerationStructure(bottom);
            cmd->UpdateAccelerationStructure(top, instances);
        }
        cmd->End();
        device->SubmitAndWait(cmd);

        bvh.Build({ { grid.vertices, grid.indices } }, transforms);
        CheckSame(device, ManualScene(top), bvh, MakeRays(random, 20000, 2.0f), 5);
    }
}

GPU_TEST(RayTracingInvalidInput) {
    CHECK(ComputeRayTracingScene::Create(device, SceneBVH()) == nullptr);
    CHECK(HardwareRayTracingScene::Create(device, {}) == nullptr);
    CHECK(HardwareRayTracingScene::Create(device, { {}, {} }) == nullptr);

    Random random;
    const Geometry soup = TriangleSoup(random, 10, 0.5f);
    const Scenes scenes(device, { &soup });
    SceneBVH other;
    other.Build({ { soup.vertices, soup.indices }, { soup.vertices, soup.indices } });
    CHECK(scenes.compute && !scenes.compute->SetInstances(other));       // Other meshes
    CHECK(scenes.compute && !scenes.compute->SetInstances(SceneBVH()));  // Nothing left
    CHECK(!scenes.hardware || !scenes.hardware->SetTransforms({}));
    CHECK(!scenes.hardware || !scenes.hardware->SetTransforms({ glm::mat4(0.0f) }));

    for (const RayTracingScene* scene : scenes.All()) {
        RayTracingComparison result;
        CHECK(CompareWithCPU(device, *scene, scenes.bvh, {}, result) && result.rays == 0);
    }

    // Rays that are not finite hit nothing. In a large model they could hang the GPU.
    std::vector<Ray> rays;
    for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() }) {
        for (int axis = 0; axis < 3; ++axis) {
            rays.push_back(MakeRay(random.Vec3(-1.0f, 1.0f), random.Vec3(-1.0f, 1.0f)));
            rays.back().origin[axis] = bad;
            rays.push_back(MakeRay(random.Vec3(-1.0f, 1.0f), random.Vec3(-1.0f, 1.0f)));
            rays.back().direction[axis] = bad;
        }
    }
    for (const RayTracingScene* scene : scenes.All()) {
        RayTracingComparison result;
        CHECK(CompareWithCPU(device, *scene, scenes.bvh, rays, result));
        CHECK(result.hits == 0 && result.hitOrMiss == 0 && result.anyHit == 0);
    }

    if (HasHardware(device)) {
        // Buffers that were not created for it
        auto buffers = MakeBuffers(*device, soup);
        rhi::BufferDesc desc{};
        desc.usage = rhi::BufferUsage::Vertex;
        desc.memoryUsage = rhi::MemoryUsage::CPUToGPU;
        desc.size = buffers.vertices->GetSize();
        buffers.vertices = device->CreateBuffer(desc);
        CHECK(HardwareRayTracingScene::Create(device, { buffers }) == nullptr);
    } else {
        CHECK(device->CreateAccelerationStructure({}) == nullptr);
    }
}
