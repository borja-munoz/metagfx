// ============================================================================
// include/metagfx/rhi/Types.h - Core RHI Types and Enums
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include <string>
#include <vector>

namespace metagfx {
namespace rhi {

// Forward declarations
class GraphicsDevice;
class SwapChain;
class CommandBuffer;
class Buffer;
class Texture;
class Shader;
class Pipeline;
class RenderPass;

// ============================================================================
// Enumerations
// ============================================================================

enum class GraphicsAPI {
    Vulkan,
    Direct3D12,
    Metal,
    WebGPU
};

enum class BufferUsage {
    Vertex      = 1 << 0,
    Index       = 1 << 1,
    Uniform     = 1 << 2,
    Storage     = 1 << 3,
    TransferSrc = 1 << 4,
    TransferDst = 1 << 5,
    AccelerationStructureInput = 1 << 6  // Triangles for hardware ray tracing
};

inline BufferUsage operator|(BufferUsage a, BufferUsage b) {
    return static_cast<BufferUsage>(static_cast<int>(a) | static_cast<int>(b));
}

inline BufferUsage operator&(BufferUsage a, BufferUsage b) {
    return static_cast<BufferUsage>(static_cast<int>(a) & static_cast<int>(b));
}

// Uses of a buffer that BufferMemoryBarrier() puts in order
enum class BufferAccess {
    HostWrite,
    HostRead,
    CopyRead,
    CopyWrite,
    ComputeRead,
    ComputeWrite,
    FragmentRead
};

enum class RayTracingSupport {
    None,
    Compute,  // Compute shaders can trace a BVH in storage buffers
    Hardware  // AccelerationStructure is available
};

enum class MemoryUsage {
    GPUOnly,        // Device local, not visible to CPU
    CPUToGPU,       // CPU writes, GPU reads (staging, dynamic)
    GPUToCPU,       // GPU writes, CPU reads (readback)
    CPUOnly         // CPU only (for staging)
};

enum class ShaderStage {
    Vertex      = 1 << 0,
    Fragment    = 1 << 1,
    Compute     = 1 << 2,
    Geometry    = 1 << 3,
    TessellationControl = 1 << 4,
    TessellationEvaluation = 1 << 5
};

inline ShaderStage operator|(ShaderStage a, ShaderStage b) {
    return static_cast<ShaderStage>(static_cast<int>(a) | static_cast<int>(b));
}

inline ShaderStage operator&(ShaderStage a, ShaderStage b) {
    return static_cast<ShaderStage>(static_cast<int>(a) & static_cast<int>(b));
}

// Backend-agnostic descriptor types
enum class DescriptorType {
    UniformBuffer,
    StorageBuffer,           // Read-only in shaders
    ReadWriteStorageBuffer,  // Compute shaders only
    SampledTexture,      // Texture + sampler combined
    StorageTexture,      // Read/write texture
    Sampler,             // Standalone sampler
    AccelerationStructure  // Top level. Compute and fragment shaders.
};

enum class PrimitiveTopology {
    TriangleList,
    TriangleStrip,
    LineList,
    LineStrip,
    PointList
};

enum class PolygonMode {
    Fill,
    Line,
    Point
};

enum class CullMode {
    None,
    Front,
    Back,
    FrontAndBack
};

enum class FrontFace {
    Clockwise,
    CounterClockwise
};

enum class CompareOp {
    Never,
    Less,
    Equal,
    LessOrEqual,
    Greater,
    NotEqual,
    GreaterOrEqual,
    Always
};

enum class Format {
    Undefined,
    
    // 8-bit formats
    R8_UNORM,
    R8_SNORM,
    R8_UINT,
    R8_SINT,
    
    // 16-bit formats
    R16_UNORM,
    R16_SNORM,
    R16_UINT,
    R16_SINT,
    R16_SFLOAT,
    
    // 32-bit formats
    R32_UINT,
    R32_SINT,
    R32_SFLOAT,
    
    // Two component 8-bit
    R8G8_UNORM,
    R8G8_SNORM,
    R8G8_UINT,
    R8G8_SINT,
    
    // Two component 16-bit
    R16G16_UNORM,
    R16G16_SNORM,
    R16G16_UINT,
    R16G16_SINT,
    R16G16_SFLOAT,
    
    // Two component 32-bit
    R32G32_UINT,
    R32G32_SINT,
    R32G32_SFLOAT,
    
    // Three component 32-bit
    R32G32B32_UINT,
    R32G32B32_SINT,
    R32G32B32_SFLOAT,
    
    // Four component 8-bit
    R8G8B8A8_UNORM,
    R8G8B8A8_SNORM,
    R8G8B8A8_UINT,
    R8G8B8A8_SINT,
    R8G8B8A8_SRGB,
    
    B8G8R8A8_UNORM,
    B8G8R8A8_SRGB,
    
    // Four component 16-bit
    R16G16B16A16_UNORM,
    R16G16B16A16_SNORM,
    R16G16B16A16_UINT,
    R16G16B16A16_SINT,
    R16G16B16A16_SFLOAT,
    
    // Four component 32-bit
    R32G32B32A32_UINT,
    R32G32B32A32_SINT,
    R32G32B32A32_SFLOAT,
    
    // Depth/Stencil formats
    D16_UNORM,
    D32_SFLOAT,
    D24_UNORM_S8_UINT,
    D32_SFLOAT_S8_UINT
};

enum class TextureType {
    Texture2D,
    TextureCube,
    Texture3D,
    Texture2DArray  // arrayLayers images of the same size, even if there is only one
};

enum class TextureUsage {
    Sampled         = 1 << 0,
    Storage         = 1 << 1,
    ColorAttachment = 1 << 2,
    DepthStencilAttachment = 1 << 3,
    TransferSrc     = 1 << 4,
    TransferDst     = 1 << 5
};

inline TextureUsage operator|(TextureUsage a, TextureUsage b) {
    return static_cast<TextureUsage>(static_cast<int>(a) | static_cast<int>(b));
}

enum class Filter {
    Nearest,
    Linear
};

enum class SamplerAddressMode {
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder
};

// ============================================================================
// Structures
// ============================================================================

struct DeviceInfo {
    std::string deviceName;
    GraphicsAPI api;
    uint32 apiVersion;
    uint64 deviceMemory;
    RayTracingSupport rayTracing = RayTracingSupport::None;
    uint64 maxStorageBufferSize = 128 * 1024 * 1024;  // That a shader can use. Every API allows this much.
    uint32 maxTextureSize = 4096;  // Width and height of 2D textures. Every API allows this much.
};

struct BufferDesc {
    uint64 size = 0;
    BufferUsage usage;
    MemoryUsage memoryUsage = MemoryUsage::GPUOnly;
    const char* debugName = nullptr;
};

struct TextureDesc {
    TextureType type = TextureType::Texture2D;
    uint32 width = 1;
    uint32 height = 1;
    uint32 depth = 1;
    uint32 mipLevels = 1;
    uint32 arrayLayers = 1;
    Format format = Format::R8G8B8A8_UNORM;
    TextureUsage usage;
    const char* debugName = nullptr;
};

struct SamplerDesc {
    Filter minFilter = Filter::Linear;
    Filter magFilter = Filter::Linear;
    Filter mipmapMode = Filter::Linear;
    SamplerAddressMode addressModeU = SamplerAddressMode::Repeat;
    SamplerAddressMode addressModeV = SamplerAddressMode::Repeat;
    SamplerAddressMode addressModeW = SamplerAddressMode::Repeat;
    float mipLodBias = 0.0f;
    float minLod = 0.0f;
    float maxLod = 1000.0f;
    bool anisotropyEnable = false;
    float maxAnisotropy = 1.0f;
    // Comparison sampler for shadow mapping
    bool enableCompare = false;
    CompareOp compareOp = CompareOp::Less;
};

struct FramebufferDesc {
    Ref<Texture> depthAttachment;  // Required: depth texture
    std::vector<Ref<Texture>> colorAttachments;  // Optional: color attachments (empty for depth-only)
    const char* debugName = nullptr;
};

struct ShaderDesc {
    ShaderStage stage;
    std::vector<uint8> code;  // Shader bytecode (SPIRV, DXIL, etc.)
    std::string entryPoint = "main";
    const char* debugName = nullptr;
};

struct VertexAttribute {
    uint32 location;
    Format format;
    uint32 offset;
    uint32 binding;
};

struct VertexInputLayout {
    std::vector<VertexAttribute> attributes;
    uint32 stride;
};

// Vertex input rate (per-vertex or per-instance)
enum class VertexInputRate {
    Vertex,
    Instance
};

// Vertex input binding description
struct VertexInputBinding {
    uint32_t binding = 0;
    uint32_t stride = 0;
    VertexInputRate inputRate = VertexInputRate::Vertex;
};

// Vertex input state for pipeline
struct VertexInputState {
    std::vector<VertexInputBinding> bindings;
    std::vector<VertexAttribute> attributes;
};

struct RasterizationState {
    PolygonMode polygonMode = PolygonMode::Fill;
    CullMode cullMode = CullMode::Back;
    FrontFace frontFace = FrontFace::CounterClockwise;
    bool depthClampEnable = false;
    bool depthBiasEnable = false;
    float depthBiasConstantFactor = 0.0f;
    float depthBiasSlopeFactor = 0.0f;
    float lineWidth = 1.0f;
};

struct DepthStencilState {
    bool depthTestEnable = true;
    bool depthWriteEnable = true;
    CompareOp depthCompareOp = CompareOp::Less;
    bool stencilTestEnable = false;
};

struct ColorAttachmentState {
    bool blendEnable = false;
    // Blend operations will be added when needed
};

struct PipelineDesc {
    Ref<Shader> vertexShader;
    Ref<Shader> fragmentShader;
    VertexInputLayout vertexInput;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    RasterizationState rasterization;
    DepthStencilState depthStencil;
    std::vector<ColorAttachmentState> colorAttachments;
    bool depthOnly = false;  // Pipeline is used in passes without color attachments (e.g. shadow maps)
    bool colorWriteEnable = true;  // Off: draws only depth in a pass that has color attachments
    const char* debugName = nullptr;
    VertexInputState vertexInputState;
    Ref<class DescriptorSet> descriptorSetLayout = nullptr;  // Optional: for WebGPU explicit pipeline layout
};

struct Viewport {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float minDepth = 0.0f;
    float maxDepth = 1.0f;
};

struct Rect2D {
    int32 x = 0;
    int32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
};

struct ClearValue {
    struct DepthStencilValue {
        float depth;
        uint32 stencil;
    };

    union {
        float color[4];
        DepthStencilValue depthStencil;
    };
};

// Forward declarations for descriptor binding
class AccelerationStructure;
class Buffer;
class Texture;
class Sampler;

// Backend-agnostic descriptor binding description
struct DescriptorBindingDesc {
    uint32 binding = 0;
    DescriptorType type = DescriptorType::UniformBuffer;
    ShaderStage stageFlags = ShaderStage::Vertex;

    // Resources (only set the ones relevant to the descriptor type)
    Ref<Buffer> buffer;    // For UniformBuffer, StorageBuffer
    Ref<Texture> texture;  // For SampledTexture, StorageTexture
    Ref<Sampler> sampler;  // For SampledTexture, Sampler
    Ref<AccelerationStructure> accelerationStructure = nullptr;
};

// Descriptor set layout description
struct ComputePipelineDesc {
    Ref<Shader> shader;
    Ref<class DescriptorSet> descriptorSetLayout;  // Any set with the bindings that will be used
    const char* debugName = nullptr;
};

struct DescriptorSetDesc {
    std::vector<DescriptorBindingDesc> bindings;
    const char* debugName = nullptr;
};

} // namespace rhi
} // namespace metagfx