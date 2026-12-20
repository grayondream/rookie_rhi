#include "backends/gl/gl_internal.h"

#include <algorithm>
#include <cstdint>
#include <new>

namespace rookie::rhi::gl {

GlQueryPool::GlQueryPool(GlDevice* device, uint32_t capacity) : device_(device), capacity_(capacity) {
    if (device_ == nullptr || capacity_ == 0) {
        return;
    }
    queries_ = new (std::nothrow) GLuint[capacity_]();
    if (queries_ == nullptr) {
        return;
    }
    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        delete[] queries_;
        queries_ = nullptr;
        return;
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    glGenQueries(static_cast<GLsizei>(capacity_), queries_);
    if (glGetError() != GL_NO_ERROR || queries_[0] == 0) {
        delete[] queries_;
        queries_ = nullptr;
    }
}

GlQueryPool::~GlQueryPool() {
    if (queries_ == nullptr) {
        return;
    }
    if (device_ != nullptr) {
        GlContextScope scope(&device_->context());
        if (scope.ok()) {
            glDeleteQueries(static_cast<GLsizei>(capacity_), queries_);
        }
    }
    delete[] queries_;
    queries_ = nullptr;
}

void GlQueryPool::reset_segment(uint32_t /*base*/, uint32_t /*count*/) {
    // glQueryCounter overwrites a query object on the next timestamp write; synchronous
    // submission also guarantees previous query results have completed before reuse.
}

BackendTimestampResult GlQueryPool::resolve(uint32_t start, uint32_t count) {
    BackendTimestampResult result;
    result.values.assign(count, 0);
    result.available.assign(count, 0);
    if (device_ == nullptr || queries_ == nullptr || count == 0) {
        return result;
    }
    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        return result;
    }
    bool disjoint = false;
    if (device_->disjoint_timer()) {
        GLint value = 0;
        glGetIntegerv(GL_GPU_DISJOINT_EXT, &value);
        disjoint = value != 0;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t index = start + i;
        if (index >= capacity_) {
            break;
        }
        GLuint64 available = 0;
        glGetQueryObjectui64v(queries_[index], GL_QUERY_RESULT_AVAILABLE, &available);
        if (available == 0 || disjoint) {
            continue;
        }
        GLuint64 value = 0;
        glGetQueryObjectui64v(queries_[index], GL_QUERY_RESULT, &value);
        result.values[i] = static_cast<uint64_t>(value);
        result.available[i] = 1;
    }
    return result;
}

}  // namespace rookie::rhi::gl
