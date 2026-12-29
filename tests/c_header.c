#include <backup/core.h>
#include <stddef.h>

int exercise_c_api(void) {
    bm_error error = {BM_OK, {0}};
    bm_cancel_t token = bm_cancel_create();
    if (!token || !bm_version()) {
        bm_cancel_destroy(token);
        return BM_ERR_INTERNAL;
    }
    bm_backup_options backup = {sizeof(bm_backup_options)};
    bm_restore_options restore = {sizeof(bm_restore_options)};
    bm_backup_result saved = {sizeof(bm_backup_result)};
    bm_restore_result restored = {sizeof(bm_restore_result)};
    if (bm_backup_execute(&backup, &saved, NULL, NULL, token, NULL) != BM_ERR_INVALID_ARG ||
        bm_restore_execute(&restore, &restored, NULL, NULL, token, NULL) != BM_ERR_INVALID_ARG) {
        bm_cancel_destroy(token);
        return BM_ERR_INTERNAL;
    }
    bm_cancel_request(token);
    bm_cancel_destroy(token);
    bm_free(NULL);
    return error.code;
}
