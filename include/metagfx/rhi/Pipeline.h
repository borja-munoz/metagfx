// ============================================================================
// include/metagfx/rhi/Pipeline.h
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"

namespace metagfx {
namespace rhi {

class Pipeline {
public:
    virtual ~Pipeline() = default;

    virtual bool IsCompute() const { return false; }
    
protected:
    Pipeline() = default;
};

} // namespace rhi
} // namespace metagfx
