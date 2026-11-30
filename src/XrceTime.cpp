#include <uxr/client/util/time.h>
#if defined(ESP_PLATFORM)
#include <esp_timer.h>
#else
#include <chrono>
#endif

// This platform source replaces upstream util/time.c at build time. Keeping it
// outside vendor/ preserves every pinned file and provides monotonic deadlines.
extern "C" int64_t uxr_nanos(void) {
#if defined(ESP_PLATFORM)
    return esp_timer_get_time() * int64_t{1000};
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
extern "C" int64_t uxr_millis(void) {
    return uxr_nanos() / int64_t{1000000};
}
