#pragma once

#ifndef polymer_gl_gpu_timestamps_hpp
#define polymer_gl_gpu_timestamps_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include <algorithm>
#include <vector>

// GPU time of numbered scopes, from pairs of GL_TIMESTAMP counters kept for `frames_in_flight` frames
// (adapted from apps/3dgs-viewer's gpu_pass_timers). Unlike gl_gpu_timer (GL_TIME_ELAPSED, one query
// active at a time), scopes may nest and overlap; a scope's time includes any GPU idle inside it.
// end_frame() reads the oldest frame's slot and blocks until its counters are available, so with one
// frame in flight it belongs after a glFinish. A scope a frame did not close reads as -1.
class gl_gpu_timestamps
{
    uint32_t scope_count = 0;
    uint32_t ring = 0;
    uint64_t frame = 0;
    std::vector<GLuint> queries;        // [slot][scope][begin, end]
    std::vector<uint8_t> closed;        // [slot][scope]: end() was called in that slot's frame
    std::vector<float> milliseconds;    // per scope, from the last slot read

    uint32_t slot() const { return static_cast<uint32_t>(frame % ring); }
    GLuint query(uint32_t s, uint32_t scope, uint32_t which) const { return queries[(size_t(s) * scope_count + scope) * 2 + which]; }

public:

    gl_gpu_timestamps(uint32_t scopes, uint32_t frames_in_flight)
        : scope_count(scopes), ring(std::max(frames_in_flight, 1u)), queries(size_t(scopes) * std::max(frames_in_flight, 1u) * 2),
          closed(size_t(scopes) * std::max(frames_in_flight, 1u), 0), milliseconds(scopes, -1.0f)
    {
        glCreateQueries(GL_TIMESTAMP, static_cast<GLsizei>(queries.size()), queries.data());
    }

    ~gl_gpu_timestamps() { glDeleteQueries(static_cast<GLsizei>(queries.size()), queries.data()); }
    gl_gpu_timestamps(const gl_gpu_timestamps &) = delete;
    gl_gpu_timestamps & operator = (const gl_gpu_timestamps &) = delete;

    void begin(uint32_t scope) { glQueryCounter(query(slot(), scope, 0), GL_TIMESTAMP); }

    void end(uint32_t scope)
    {
        glQueryCounter(query(slot(), scope, 1), GL_TIMESTAMP);
        closed[size_t(slot()) * scope_count + scope] = 1;
    }

    // Closes the current frame, then reads the slot the next frame reuses (with one frame in flight, the one just closed)
    void end_frame()
    {
        ++frame;
        const uint32_t s = slot();
        for (uint32_t scope = 0; scope < scope_count; ++scope)
        {
            uint8_t & was_closed = closed[size_t(s) * scope_count + scope];
            if (!was_closed) { milliseconds[scope] = -1.0f; continue; }
            GLuint64 t0 = 0, t1 = 0;
            glGetQueryObjectui64v(query(s, scope, 0), GL_QUERY_RESULT, &t0);
            glGetQueryObjectui64v(query(s, scope, 1), GL_QUERY_RESULT, &t1);
            milliseconds[scope] = static_cast<float>(double(t1 - t0) * 1e-6);
            was_closed = 0;
        }
    }

    float last_ms(uint32_t scope) const { return milliseconds[scope]; }
};

#endif // end polymer_gl_gpu_timestamps_hpp
