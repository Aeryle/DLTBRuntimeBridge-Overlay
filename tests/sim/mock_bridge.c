// SPDX-License-Identifier: MIT
/*
 * A stand-in for DLTBRuntimeBridge, for the offline simulation only.
 *
 * It implements the handful of ABI 3 calls a client needs to start and to get
 * a turn on an "update phase" that the simulation host pumps. It knows nothing
 * about the game and is never shipped.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../../third_party/DLTBRuntimeBridgeAPI3.h"

#define MOCK_MAX_TASKS 256

typedef struct mock_task { uint64_t id; dltb_client client; dltb_task_fn fn; void *context; } mock_task;

static CRITICAL_SECTION g_lock;
static mock_task g_tasks[MOCK_MAX_TASKS];
static unsigned g_task_count;
static uint64_t g_next_id = 1;
static volatile LONG g_playable, g_pass, g_fail, g_check_failures, g_errors;
static __declspec(thread) int t_in_update;
static char g_names[16][64];

static dltb_status register_client(const dltb_manifest *manifest, dltb_client *out) {
    EnterCriticalSection(&g_lock);
    out->id = g_next_id++;
    if (out->id < 16 && manifest->name) strncpy_s(g_names[out->id], 64, manifest->name, _TRUNCATE);
    LeaveCriticalSection(&g_lock);
    printf("[mock] registered client %llu: %s\n", (unsigned long long)out->id, manifest->name ? manifest->name : "?");
    return DLTB_OK;
}
static dltb_status unregister_client(dltb_client client) { printf("[mock] unregistered client %llu\n", (unsigned long long)client.id); return DLTB_OK; }
static dltb_status report_loaded(dltb_client client, const char *summary) {
    printf("[mock] %s loaded; %s\n", client.id < 16 ? g_names[client.id] : "?", summary ? summary : "");
    return DLTB_OK;
}

static dltb_status state_read(dltb_client client, const char *path, dltb_subject subject, dltb_value *value) {
    (void)client; (void)subject;
    if (path && strcmp(path, "session.playable") == 0) {
        value->type = DLTB_T_BOOL;
        value->num.boolean = (uint8_t)(g_playable != 0);
        return DLTB_OK;
    }
    return DLTB_UNKNOWN_PATH;
}

static dltb_scope scope_current(void) { return t_in_update ? DLTB_SCOPE_UPDATE : DLTB_SCOPE_ANY; }
static dltb_status scope_schedule(dltb_client client, dltb_task_fn fn, void *context, dltb_task *task_out) {
    dltb_status status = DLTB_NO_CAPACITY;
    EnterCriticalSection(&g_lock);
    if (g_task_count < MOCK_MAX_TASKS) {
        mock_task *t = &g_tasks[g_task_count++];
        t->id = g_next_id++; t->client = client; t->fn = fn; t->context = context;
        if (task_out) task_out->id = t->id;
        status = DLTB_OK;
    }
    LeaveCriticalSection(&g_lock);
    return status;
}
static dltb_status scope_cancel(dltb_client client, dltb_task task) {
    unsigned i;
    dltb_status status = DLTB_NOT_FOUND;
    (void)client;
    EnterCriticalSection(&g_lock);
    for (i = 0; i < g_task_count; ++i)
        if (g_tasks[i].id == task.id) { g_tasks[i] = g_tasks[--g_task_count]; status = DLTB_OK; break; }
    LeaveCriticalSection(&g_lock);
    return status;
}

static void log_write(dltb_client client, dltb_log_class line_class, const char *message) {
    static const char *const classes[] = {"?", "INFO", "DEBUG", "TRACE", "WARN", "ERROR"};
    if (!message) return;
    if (strstr(message, "SIM-RESULT PASS")) InterlockedIncrement(&g_pass);
    if (strstr(message, "SIM-RESULT FAIL")) InterlockedIncrement(&g_fail);
    if (strstr(message, "SIM CHECK FAILED")) InterlockedIncrement(&g_check_failures);
    if (line_class == DLTB_LOG_CLASS_ERROR) InterlockedIncrement(&g_errors);
    printf("[%s] %-5s %s\n", client.id < 16 ? g_names[client.id] : "?", (unsigned)line_class < 6 ? classes[line_class] : "?", message);
    fflush(stdout);
}
static dltb_log_level log_level(dltb_client client) { (void)client; return DLTB_LOG_TRACE; }

static dltb_status events_subscribe(dltb_client client, const char *pattern, dltb_phase phase, int32_t priority, uint32_t options, dltb_event_fn callback,
                                    void *context, dltb_subscription *out) {
    (void)client; (void)pattern; (void)phase; (void)priority; (void)options; (void)callback; (void)context; (void)out;
    return DLTB_UNSUPPORTED;
}
static dltb_status events_unsubscribe(dltb_client client, dltb_subscription subscription) { (void)client; (void)subscription; return DLTB_OK; }

/* A handful of fake world objects, for the example script's run. */
static const float g_boxes[3][3] = {{120.5f, 12.0f, -340.25f}, {-80.0f, 3.5f, 44.0f}, {900.0f, 20.0f, 1000.0f}};
static volatile LONG g_first_box_reads;

static dltb_status world_find(dltb_client client, const char *class_name, float radius, dltb_world_object *buffer, uint32_t element_bytes,
                              uint32_t capacity, uint32_t *count_out, uint32_t *matched_out) {
    uint32_t n = 0, i, total = 0;
    (void)client; (void)radius;
    if (class_name && strcmp(class_name, "Container") == 0) total = 3;
    else if (class_name && strcmp(class_name, "CollectableObject") == 0) total = 1;
    for (i = 0; i < total && n < capacity; ++i, ++n) {
        dltb_world_object *o = (dltb_world_object *)((char *)buffer + (size_t)i * element_bytes);
        o->handle = total == 3 ? 1001u + i : 1100u;
        o->position[0] = total == 3 ? g_boxes[i][0] : 5.0f;
        o->position[1] = total == 3 ? g_boxes[i][1] : 6.0f;
        o->position[2] = total == 3 ? g_boxes[i][2] : 7.0f;
        o->distance_m = 10.0f * (float)(i + 1);
    }
    if (count_out) *count_out = n;
    if (matched_out) *matched_out = total;
    return n < total ? DLTB_NO_CAPACITY : DLTB_OK;
}

static dltb_status world_read_field(dltb_client client, uint64_t handle, const char *field, dltb_value *value) {
    (void)client;
    if (handle >= 1001 && handle <= 1003 && strcmp(field, "m_State") == 0 && value->type == DLTB_T_I32) {
        /* the first box is closed when first seen and gets looted a little later */
        if (handle == 1001) value->num.i32 = InterlockedIncrement(&g_first_box_reads) > 1 ? 5 : 2;
        else value->num.i32 = handle == 1002 ? 5 : 7;
        return DLTB_OK;
    }
    if (handle == 1100 && strcmp(field, "m_IsCollected") == 0 && value->type == DLTB_T_BOOL) { value->num.boolean = 0; return DLTB_OK; }
    return DLTB_NO_SUBJECT;
}

static dltb_status world_view_position(dltb_client client, float position[3]) {
    (void)client;
    position[0] = 1.0f; position[1] = 2.0f; position[2] = 3.0f;
    return DLTB_OK;
}

static dltb_status world_zone_threat(dltb_client client, int32_t *tier, float *progress, uint64_t *generation) {
    (void)client;
    *tier = 2; *progress = 0.4f; *generation = 1;
    return DLTB_OK;
}

static dltb_ns_world g_world_ns;
static dltb_build_info g_build = {sizeof(dltb_build_info), 1, "mock", "mock"};
static dltb_ns_client g_client_ns;
static dltb_ns_state g_state_ns;
static dltb_ns_scope g_scope_ns;
static dltb_ns_log g_log_ns;
static dltb_ns_events g_events_ns;
static dltb_api g_api;

__declspec(dllexport) const dltb_api *DLTBBridgeGetAPI3(uint32_t abi) { return abi == DLTB_API3_ABI ? &g_api : NULL; }

/* One update phase: everything queued so far runs, on the caller's thread. */
__declspec(dllexport) unsigned MockPump(void) {
    static mock_task batch[MOCK_MAX_TASKS];
    unsigned count, i;
    EnterCriticalSection(&g_lock);
    count = g_task_count;
    memcpy(batch, g_tasks, count * sizeof batch[0]);
    g_task_count = 0;
    LeaveCriticalSection(&g_lock);
    t_in_update = 1;
    for (i = 0; i < count; ++i) batch[i].fn(DLTB_SCOPE_UPDATE, batch[i].context);
    t_in_update = 0;
    return count;
}
__declspec(dllexport) void MockSetPlayable(int playable) { InterlockedExchange(&g_playable, playable); }
__declspec(dllexport) void MockResults(int *pass, int *fail, int *check_failures, int *errors) {
    *pass = g_pass; *fail = g_fail; *check_failures = g_check_failures; *errors = g_errors;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)instance; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_lock);
        g_client_ns.struct_bytes = sizeof g_client_ns;
        g_client_ns.register_client = register_client;
        g_client_ns.unregister_client = unregister_client;
        g_client_ns.report_loaded = report_loaded;
        g_state_ns.struct_bytes = sizeof g_state_ns;
        g_state_ns.read = state_read;
        g_scope_ns.struct_bytes = sizeof g_scope_ns;
        g_scope_ns.current = scope_current;
        g_scope_ns.schedule = scope_schedule;
        g_scope_ns.cancel = scope_cancel;
        g_log_ns.struct_bytes = sizeof g_log_ns;
        g_log_ns.write = log_write;
        g_log_ns.level = log_level;
        g_events_ns.struct_bytes = sizeof g_events_ns;
        g_events_ns.subscribe = events_subscribe;
        g_events_ns.unsubscribe = events_unsubscribe;
        g_api.struct_bytes = sizeof g_api;
        g_api.abi = DLTB_API3_ABI;
        g_api.build = &g_build;
        g_api.client = &g_client_ns;
        g_api.state = &g_state_ns;
        g_api.scope = &g_scope_ns;
        g_api.log = &g_log_ns;
        g_api.events = &g_events_ns;
        g_world_ns.struct_bytes = sizeof g_world_ns;
        g_world_ns.find = world_find;
        g_world_ns.read_field = world_read_field;
        g_world_ns.view_position = world_view_position;
        g_world_ns.read_zone_threat = world_zone_threat;
        g_api.world = &g_world_ns;
    }
    return TRUE;
}
