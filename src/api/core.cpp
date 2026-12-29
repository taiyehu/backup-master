#include "adapter.h"
#include <memory>

const char* __cdecl bm_version(void) {
    return BM_VERSION;
}

bm_cancel_t __cdecl bm_cancel_create(void) {
    try {
        return std::make_unique<bm_cancel>().release();
    } catch (...) {
        return nullptr;
    }
}

void __cdecl bm_cancel_request(bm_cancel_t handle) {
    if (handle) {
        handle->token.request();
    }
}

void __cdecl bm_cancel_destroy(bm_cancel_t handle) {
    std::unique_ptr<bm_cancel> owner(handle);
}

void __cdecl bm_free(void* data) {
    if (data) {
        HeapFree(GetProcessHeap(), 0, data);
    }
}
