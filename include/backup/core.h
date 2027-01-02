#ifndef BACKUP_CORE_H
#define BACKUP_CORE_H

#include <stdint.h>

#ifdef BM_BUILD_DLL
#define BM_API __declspec(dllexport)
#else
#define BM_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum bm_error_code {
    BM_OK = 0,
    BM_ERR_INVALID_ARG = 1,
    BM_ERR_NOT_FOUND = 2,
    BM_ERR_IO = 3,
    BM_ERR_FORMAT = 4,
    BM_ERR_PASSWORD = 5,
    BM_ERR_INTEGRITY = 6,
    BM_ERR_CONFLICT = 7,
    BM_ERR_UNSUPPORTED = 8,
    BM_ERR_CANCELLED = 9,
    BM_ERR_BUSY = 10,
    BM_ERR_FILTER_EMPTY = 11,
    BM_ERR_INTERNAL = 12,
    BM_ERR_PASSWORD_REQUIRED = 13
};

typedef struct bm_error {
    int32_t code;
    char message[512]; /* 中文 UTF-8，含结尾的 NUL */
} bm_error;

typedef struct bm_cancel bm_cancel;
typedef bm_cancel* bm_cancel_t;

typedef struct bm_progress {
    int32_t phase; /* 0 校验 1 扫描 2 写入 3 还原 4 验证 5 清理 */
    uint64_t processed_bytes;
    uint64_t total_bytes;
    char current_path[260]; /* UTF-8 相对路径，可截断 */
} bm_progress;

/* info 仅在回调期间有效，user_data 由调用方持有。 */
typedef void (__cdecl *bm_progress_fn)(const bm_progress* info, void* user_data);

/* 库持有，卸载前有效。 */
BM_API const char* __cdecl bm_version(void);

/* 创建失败返回空指针。可跨线程重复请求，执行与请求结束后再销毁。 */
BM_API bm_cancel_t __cdecl bm_cancel_create(void);
BM_API void __cdecl bm_cancel_request(bm_cancel_t handle);
BM_API void __cdecl bm_cancel_destroy(bm_cancel_t handle);

/* 每个非空顶层动态结果整体释放一次。不得用于句柄或版本字符串。 */
BM_API void __cdecl bm_free(void* data);

enum bm_overwrite_policy {
    BM_OVERWRITE_UNIQUE = 0, BM_OVERWRITE_REPLACE = 1, BM_OVERWRITE_FAIL = 2
};

enum bm_compression { BM_NONE, BM_RLE, BM_HUFFMAN, BM_LZ77 };
enum bm_metadata_mode { BM_METADATA_DEFAULT, BM_METADATA_NONE, BM_METADATA_STRICT };

/* 字段名与 CLI 同名，省略 --。时间使用 UTC YYYY-MM-DD 或 YYYY-MM-DDThh:mm:ss。
   路径相对源目录。name 和 exclude-name 按末级名称匹配，排除目录时跳过子树。
   类型为 file/dir/symlink/hardlink/junction。 */
typedef struct bm_filter {
    const char* key;
    const char* value;
} bm_filter;

typedef struct bm_backup_options {
    uint32_t struct_size;
    const char* source_root; /* 一个普通文件或目录，只有目录支持筛选 */
    const char* archive_path;
    int32_t overwrite; /* 缺省 BM_OVERWRITE_UNIQUE */
    const char* password; /* NULL 表示不加密，非空密码由调用方保管并清零 */
    int32_t compression;
    uint32_t filter_count;
    const bm_filter* filters;
} bm_backup_options;

typedef struct bm_backup_result {
    uint32_t struct_size;
    char* archive_path;
    uint64_t entry_count;
    uint64_t data_bytes;
    char* warnings; /* 成功时的可选 UTF-8 文本，调用方用 bm_free 释放 */
} bm_backup_result;

/* 返回静态、以 | 分隔的筛选类型名，不得修改或释放。 */
BM_API const char* __cdecl bm_supported_file_types(void);

typedef struct bm_restore_options {
    uint32_t struct_size;
    const char* archive_path;
    const char* dest_dir; /* 还原位置，禁止覆盖同名对象 */
    const char* password;
    int32_t metadata_mode;
} bm_restore_options;

typedef struct bm_residual_item {
    const char* path;
    const char* reason;
} bm_residual_item;

typedef struct bm_rollback_report {
    uint32_t struct_size;
    uint64_t count;
    const bm_residual_item* items;
} bm_rollback_report;

typedef struct bm_restore_result {
    uint32_t struct_size;
    uint64_t file_count;
    uint64_t directory_count;
    uint64_t link_count;
    bm_rollback_report* rollback;
    bm_rollback_report* warnings; /* 元数据或清理警告 */
    char* actual_path; /* 成功时的实际路径 */
} bm_restore_result;

/* 同步调用。options、result 必填，先清零并设置 struct_size。输入与回调上下文保持至返回。
   回调、取消句柄和错误输出可为空。返回后对 archive_path、actual_path、warnings、rollback 各调用一次 bm_free，
   包括失败时的非空报告。报告内的子项与字符串无需单独释放。 */
BM_API int32_t __cdecl bm_backup_execute(const bm_backup_options* options, bm_backup_result* result,
    bm_progress_fn callback, void* user_data, bm_cancel_t cancel, bm_error* error);
BM_API int32_t __cdecl bm_restore_execute(const bm_restore_options* options, bm_restore_result* result,
    bm_progress_fn callback, void* user_data, bm_cancel_t cancel, bm_error* error);

#ifndef BM_DISABLE_VERIFY
typedef struct bm_verify_options {
    uint32_t struct_size;
    const char* archive_path;
    const char* password;
} bm_verify_options;

typedef struct bm_verify_result {
    uint32_t struct_size;
    int32_t valid;
    uint64_t entry_count;
    int32_t compression;
    int32_t encrypted;
    char failed_entry[1024];
    char reason[1024];
} bm_verify_result;

/* 同步调用，输入在返回前有效。结果由调用方提供，清零并设置 struct_size。
   仅成功时统计有效。失败信息按 UTF-8 边界截断，无法定位条目时 failed_entry 为空。 */
BM_API int32_t __cdecl bm_verify_execute(const bm_verify_options* options, bm_verify_result* result,
    bm_progress_fn callback, void* user_data, bm_cancel_t cancel, bm_error* error);
#endif

/* 定时配置仅保存处理选项，不保存密码。时间为 UTC Unix 秒，0 表示按周期对齐。
   max_count 和 max_age_days 为零表示对应限制关闭。 */
typedef struct bm_schedule_config {
    uint32_t struct_size;
    const char* task_id;
    const char* name;
    const char* source_root;
    const char* archive_dir;
    const char* prefix; /* 仅实时监测使用，定时任务命名取 name */
    int64_t first_run;
    uint32_t interval_seconds;
    uint32_t max_count;
    uint32_t max_age_days;
    int32_t enabled;
    int32_t encrypted;
    int32_t compression;
    int32_t overwrite;
    uint32_t filter_count;
    const bm_filter* filters;
    int64_t next_run; /* 只读 */
    const char* last_status; /* 只读 */
    const char* password; /* 创建/更新时借用，空指针沿用凭据，查询始终为空 */
    int32_t single_file, running, local, credential_error; /* 只读 */
    uint64_t processed, total;
    int32_t last_code; /* -1 无记录 */
} bm_schedule_config;

typedef struct bm_schedule_list_result {
    uint32_t struct_size;
    uint64_t revision;
    uint64_t count;
    const bm_schedule_config* items;
    int32_t host_running;
} bm_schedule_list_result;

typedef struct bm_execution_record {
    int64_t time;
    int32_t code;
    const char* task_id;
    const char* message;
    const char* archive;
    int64_t started;
    int32_t immediate;
} bm_execution_record;

typedef struct bm_execution_list {
    uint32_t struct_size;
    uint64_t count;
    const bm_execution_record* items;
} bm_execution_list;

/* 列表由库整体分配，调用方对返回的顶层指针调用一次 bm_free。
   新建时 id 指向至少 37 字节的缓冲区。增删改成功后写回新版本。 */
/* 持久实时任务复用任务配置。interval_seconds 表示最小间隔，0 使用 60 秒。
   两类任务共享版本和 UUID 操作。列表使用 bm_free 整体释放。 */
BM_API int32_t __cdecl bm_realtime_task_list(bm_schedule_list_result** out, bm_error* error);
BM_API int32_t __cdecl bm_realtime_task_create(const bm_schedule_config* config, uint64_t expected,
    char id[37], uint64_t* revision, bm_error* error);
BM_API int32_t __cdecl bm_realtime_task_update(const bm_schedule_config* config, uint64_t expected,
    uint64_t* revision, bm_error* error);
BM_API int32_t __cdecl bm_automation_list(bm_schedule_list_result** out, bm_error* error);
BM_API int32_t __cdecl bm_schedule_list(bm_schedule_list_result** out, bm_error* error);
BM_API int32_t __cdecl bm_schedule_create(const bm_schedule_config* config, uint64_t expected,
    char id[37], uint64_t* revision, bm_error* error);
BM_API int32_t __cdecl bm_schedule_update(const bm_schedule_config* config, uint64_t expected,
    uint64_t* revision, bm_error* error);
BM_API int32_t __cdecl bm_schedule_remove(const char* id, uint64_t expected, uint64_t* revision, bm_error* error);
BM_API int32_t __cdecl bm_schedule_set_enabled(const char* id, int32_t enabled, uint64_t expected, bm_error* error);
/* 同步执行一次，取消与进度查询可在同进程其他线程发起。 */
BM_API int32_t __cdecl bm_schedule_execute(const char* id, bm_error* error);
BM_API int32_t __cdecl bm_schedule_cancel(const char* id, bm_error* error);
BM_API int32_t __cdecl bm_schedule_history(const char* id, uint32_t limit, bm_execution_list** out, bm_error* error);
BM_API int32_t __cdecl bm_schedule_set_secret(const char* id, const char* password, bm_error* error);
BM_API int32_t __cdecl bm_scheduler_start(bm_error* error);
BM_API int32_t __cdecl bm_scheduler_stop(bm_error* error);
/* 实时配置复用源、归档目录、前缀及处理选项。成功停止前保持回调上下文有效。
   不得在回调中同步停止自身。卸载库前停止所有会话和调度器。 */
BM_API int32_t __cdecl bm_realtime_start(const bm_schedule_config* config, const char* password,
    bm_progress_fn callback, void* user_data, uint64_t* session, bm_error* error);
BM_API int32_t __cdecl bm_realtime_stop(uint64_t session, bm_error* error);
BM_API int32_t __cdecl bm_execution_log_recent(uint32_t limit, bm_execution_list** out, bm_error* error);

#ifdef __cplusplus
}
#endif
#endif
