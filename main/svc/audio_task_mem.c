/*
 * The music player library (esp-audio-player) creates its "Audio Task" with a 4 KB stack
 * every time the player is loaded. A normal task stack must be ONE contiguous block of
 * internal RAM - of which this firmware has only ~10-20 KB free, in pieces. When no 4.5 KB
 * piece was left, loading failed and the watch said "Can't play".
 *
 * Fix without patching the library: the linker routes its xTaskCreatePinnedToCore() call
 * here (-Wl,--wrap, see main/CMakeLists.txt). For "Audio Task" the stack is put in PSRAM
 * (8 MB): one buffer, allocated on first use and reused for every later load, so loading
 * and unloading the player never leaks. Anything else, or if the buffer is still in use,
 * goes to the normal function unchanged.
 */
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "audio_mem";

BaseType_t __real_xTaskCreatePinnedToCore(TaskFunction_t fn, const char *const name, const uint32_t depth,
                                          void *const arg, UBaseType_t prio, TaskHandle_t *const out,
                                          const BaseType_t core);

static StaticTask_t  s_tcb;            /* TCB must be internal RAM: static, ~350 bytes */
static StackType_t  *s_stack;          /* PSRAM */
static uint32_t      s_stack_depth;
static TaskHandle_t  s_task;

BaseType_t __wrap_xTaskCreatePinnedToCore(TaskFunction_t fn, const char *const name, const uint32_t depth,
                                          void *const arg, UBaseType_t prio, TaskHandle_t *const out,
                                          const BaseType_t core)
{
    if (name && strcmp(name, "Audio Task") == 0) {
        /* the previous player task deletes itself on unload; its (static) TCB is reused */
        bool slot_free = !s_task || eTaskGetState(s_task) == eDeleted;
        if (slot_free && !s_stack) {
            s_stack = heap_caps_malloc(depth * sizeof(StackType_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            s_stack_depth = s_stack ? depth : 0;
        }
        if (slot_free && s_stack && depth <= s_stack_depth) {
            if (s_task) {
                vTaskDelay(pdMS_TO_TICKS(50));     /* let the idle task finish removing the old one */
            }
            TaskHandle_t h = xTaskCreateStaticPinnedToCore(fn, name, depth, arg, prio, s_stack, &s_tcb, core);
            if (h) {
                s_task = h;
                if (out) *out = h;
                return pdPASS;
            }
        }
        ESP_LOGW(TAG, "PSRAM stack not available - using internal RAM");
    }
    return __real_xTaskCreatePinnedToCore(fn, name, depth, arg, prio, out, core);
}
