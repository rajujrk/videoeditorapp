#pragma once

#ifdef __APPLE__
// The Objective-C runtime's autorelease pool, for C++ code on threads of its own. Core
// Video, VideoToolbox and Metal hand back autoreleased objects; on a long-lived thread
// they pile up until the thread ends unless a pool is drained per unit of work (a frame).
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);
#endif

namespace tve {

class AutoreleasePool {
public:
#ifdef __APPLE__
    AutoreleasePool() : m_pool(objc_autoreleasePoolPush()) {}
    ~AutoreleasePool() { objc_autoreleasePoolPop(m_pool); }
#else
    AutoreleasePool() = default;
    ~AutoreleasePool() = default;
#endif
    AutoreleasePool(const AutoreleasePool&) = delete;
    AutoreleasePool& operator=(const AutoreleasePool&) = delete;

#ifdef __APPLE__
private:
    void* m_pool;
#endif
};

} // namespace tve
