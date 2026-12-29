# 系统设计文档

## 1. 开发环境和工具

### 1.1 开发环境

| 项目 | 选型 |
| --- | --- |
| 目标平台 | Windows 10/11 64 位（x86-64） |
| 编程语言 | C++17 |
| 编译器与工具链 | 最低为 Visual Studio 2019 16.11（MSVC 19.29，v142），也支持 Visual Studio 2022（v143）。Windows SDK 10.0.19041 及以上 |
| 构建系统 | CMake 3.24 及以上，使用 `CMakePresets.json` 统一 Debug/Release 预设 |
| GUI 框架 | Qt 6.5 及以上（Core、Gui、Widgets 模块） |
| 加密库 | OpenSSL 3.x（EVP 接口） |
| 单元测试框架 | GoogleTest 1.14 及以上 |
| 文档与图表 | PlantUML（仓库内置 `third/plantuml/plantuml.jar`） |
| 版本管理 | Git，按功能分支开发并通过合并请求评审 |
| 开发工具 | Visual Studio 2019 16.11 或 2022（可仅安装 Build Tools）、Visual Studio Code |

编码约定：

- 源码使用 UTF-8（无 BOM）编码，缩进 4 个空格；类名使用大驼峰，函数与方法使用小驼峰，成员变量使用小驼峰，枚举值使用全大写下划线，文件名使用下划线分隔。
- 资源采用 RAII 管理，禁止裸 `new`/`delete` 管理长生命周期对象；所有 Win32 句柄、OpenSSL 上下文与临时文件均由封装类自动释放。
- 核心库不依赖 Qt；界面层不实现备份、还原、压缩、加密等核心逻辑，只调用核心库 C 接口。
- 异常只在 C++ 内部传播，不得跨越 C 接口边界；C 接口函数返回错误码并填写错误信息结构。
- 密码、密钥与派生密钥在使用后立即清零，不得写入归档、配置文件、日志或错误信息。

### 1.2 依赖库

| 依赖 | 版本 | 用途 | 引入方式 |
| --- | --- | --- | --- |
| OpenSSL | 3.x | AES-256-CBC 加解密、PKCS#7 填充、PBKDF2-HMAC-SHA-256 密钥派生、SHA-256 散列、随机数生成（`EVP_KDF`、`EVP_CIPHER`、`EVP_MD`、`RAND_bytes`） | 通过 vcpkg manifest 安装，`find_package(OpenSSL REQUIRED)`，链接 `OpenSSL::Crypto` |
| Qt | 6.5 及以上 | 图形界面控件、布局、文件对话框、事件循环与信号槽 | 通过 Qt Online Installer 安装与所选工具链兼容的 MSVC x64 套件，由 `CMAKE_PREFIX_PATH` 指定路径，链接 `Qt6::Widgets` |
| GoogleTest | 1.14 及以上 | 单元测试与集成测试 | 通过 vcpkg manifest 安装，`find_package(GTest REQUIRED)`，测试目标链接 `GTest::gtest_main` |
| Windows SDK / Win32 API | Windows 10 及以上 | 目录枚举与文件读写、文件唯一标识、符号链接与硬链接、安全描述符与 ACL、文件时间与属性、`ReadDirectoryChangesW` 目录变化通知 | 系统库 `kernel32`、`advapi32` 等，不引入第三方封装 |
| C++17 标准库 | 随编译器 | 容器、字符串、线程、互斥量、条件变量、时间与文件系统路径处理 | 编译器自带 |

压缩算法 RLE、Huffman、LZ77 与 CRC-32 由本系统自行实现，不依赖第三方压缩库；加密与散列统一使用 OpenSSL EVP 高层接口，不使用已弃用的 `AES_*`、`SHA*` 低层接口。

## 2. 总体设计

### 2.1 系统结构设计

#### 2.1.1 软件系统总体结构

BackupMaster 在 Windows 上离线运行。图形界面（`backup-master-gui.exe`）和命令行程序（`backup-master.exe`）通过同一套 C 接口调用核心库 `backup_core.dll`。两个程序均可创建、验证和还原 `.bkm` 归档。

![图 2-1 软件系统总体构件图](diagrams/export/design-2-1.png)

手动请求由接口适配模块直接分派给业务服务。定时和实时任务由自动化备份模块触发，与手动备份共用同一备份服务。业务服务决定处理哪些文件以及何时提交或回滚，打包与解包模块负责在文件条目和归档字节流之间转换。

核心库通过文件系统适配模块访问 Windows API，通过压缩与加密模块调用 OpenSSL。任务控制模块协调进程内的备份请求，并为每次操作提供独立的进度与取消状态。

#### 2.1.2 接口适配模块

`ApiAdapter` 是核心库的 C ABI 边界。业务服务使用 C++ 请求和结果对象，独立于 Qt 和公开的 C 结构体。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 请求分派 | `bm_*` 导出函数 | 将备份、还原和验证请求交给对应业务服务，将定时任务、实时会话和执行记录查询交给自动化备份模块 |
| 参数与结果转换 | 转换辅助函数 | 校验输入结构，绑定进度回调和取消句柄，按所有权约定返回结果，将异常映射为错误码和中文消息 |
| 运行时管理 | `CoreRuntime` | 按依赖顺序创建进程内共享对象，向各服务传入所需实例，退出时按相反顺序释放 |

#### 2.1.3 备份、还原与验证模块

`Operations` 提供一次性操作接口 `IOperations`。备份、还原与验证服务各自处理请求，彼此不调用。自动化备份只调用其中的备份操作 `IBackup`。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 创建备份 | `BackupService`、`DirectoryScanner`、`FilterEngine` | 校验路径和覆盖策略，扫描并筛选条目，委托打包与解包模块写入临时归档，成功后原子提交 |
| 还原备份 | `RestoreService`、`RestorePlanner`、`RestoreGuard` | 扫描归档并收集条目描述，检查目标路径和引用关系，按计划恢复内容与元数据，失败或取消时回滚 |
| 验证备份 | `VerifyService` | 按需发起只读扫描，生成验证报告或返回错误原因及可定位的出错条目 |

`BackupService` 在操作开始时申请备份任务槽，通过作用域守卫在提交或清理完成后释放。任务槽已占用时，手动请求返回 `BM_ERR_BUSY`，定时任务记录跳过，实时任务保留变化并等待。还原与验证不占用备份任务槽。互斥范围限于同一进程。

#### 2.1.4 自动化备份模块

`Automation` 通过 `IAutomation` 提供任务配置、调度、监测和执行记录查询。定时调度和实时监测随调用进程运行。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 定时调度 | `BackupScheduler`、`ScheduleStore` | 保存任务配置，计算触发时间，向工作线程交接任务快照。过期任务不补跑 |
| 实时监测 | `RealtimeBackupService`、`RealtimeSession` | 订阅目录事件，合并短时间内的变化，保留备份期间的新变化供下一轮处理 |
| 归档淘汰 | `RetentionManager` | 定时备份成功后按数量或时长淘汰本任务的旧归档，保护最新有效归档，报告删除失败项 |
| 执行记录 | `ExecutionLog`、`ExecutionRecord` | 记录自动任务的成功、失败、取消、跳过和淘汰结果，通过文件系统适配模块追加写入日志，供调用方查询 |

定时配置保存在 `%LOCALAPPDATA%\BackupMaster\schedules.ini`。会话密码仅保存在进程内存中，重启后须重新提供。缺少密码时记录失败，不调用备份服务。

#### 2.1.5 打包与解包模块

`Archive` 通过 `IArchive` 向业务服务提供按条目读写归档的能力。打包时将目录结构、文件内容、链接关系和元数据组织为单个归档，解包时将归档解析为条目描述和数据流。目标文件的创建与回滚由还原服务控制。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 格式选择 | `ArchiveFactory` | 按输出选项创建写入器，按输入魔数识别格式并创建读取器 |
| 打包 | `ArchiveWriter`、`BkmArchiveWriter` | 序列化条目，组装写入管线，计算校验值，收尾时回填归档头并关闭临时文件 |
| 解包 | `ArchiveReader`、`BkmArchiveReader` | 组装读取管线，提供逐条读取和整包扫描两种操作，收尾时检查整包完整性和尾随数据 |
| 格式适配 | `BkmFormat` | 按版本解析和校验二进制字段，在 BKM 记录与通用条目 `ArchiveEntry` 之间转换 |

读写器通过文件系统适配模块访问文件，按归档格式规定的顺序组合压缩与加密操作。只有读取全部条目并通过收尾校验后，才能判定归档有效。

#### 2.1.6 压缩与加密模块

`Codec` 通过 `ICodec` 提供字节转换和校验计算。`CodecFactory` 根据算法标识创建具体实现。条目布局、参数保存和校验范围由打包与解包模块确定。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 压缩与解压 | `CompressionCodec` | 按块执行 RLE、Huffman 或 LZ77 编解码，校验解压输出长度 |
| 加密与解密 | `Cipher`、`AesCbcCipher` | 封装 OpenSSL EVP，完成密钥派生、盐值和 IV 生成、流式转换及填充处理 |
| 散列与校验 | `Sha256Hasher`、`Crc32` | 增量计算逻辑负载散列及归档头、条目头和条目数据的校验值 |
| 流式组合 | `CompressSink`、`EncryptSink`、`DecryptSource`、`DecompressSource` | 实现共享字节流接口，按启用的转换逐层处理数据和尾块 |

#### 2.1.7 文件系统适配模块

`FileSystem` 通过 `IFileSystem` 封装 Win32 文件系统操作。业务服务决定遍历顺序、筛选条件和恢复策略，自动化备份模块决定事件合并与触发时机。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 文件与目录操作 | `FileSystemAdapter` | 封装文件句柄，执行枚举、读写、路径检查、文件标识查询、删除及原子提交 |
| 元数据 | `MetadataService` | 采集和恢复属主、主组、DACL、文件属性与时间 |
| 链接与特殊文件 | `SpecialFileHandler` | 检查平台支持范围，创建链接和特殊条目，遇到不支持的类型时报告错误 |
| 目录变化通知 | `WindowsDirectoryWatcher` | 通过 `ReadDirectoryChangesW` 监测目录变化并回调通知实时会话 |

#### 2.1.8 任务控制模块

`TaskControl` 管理进程级备份互斥和请求级任务状态。协调器由同一进程内的备份任务共享，进度报告器和取消标志仅在一次操作内共享。

| 能力 | 主要对象 | 职责 |
| --- | --- | --- |
| 备份互斥 | `TaskCoordinator` | 提供任务槽的申请、释放、等待和停止唤醒操作。只有备份服务申请和释放任务槽 |
| 进度反馈 | `ProgressReporter` | 汇总处理阶段、字节数和当前路径，按节流规则调用进度回调 |
| 取消控制 | `CancelToken` | 接收跨线程取消请求，供扫描、读写和数据转换过程在条目或分块边界检查 |

#### 2.1.9 界面与运行结构

GUI 主线程负责显示和交互，`CoreClient` 将同步的备份、还原和验证调用移至工作线程。CLI 在调用线程执行相同的 C 接口，不依赖 Qt。

核心库为定时调度与执行、目录监测和实时触发管理后台线程。退出时先停止自动触发，再取消活动的手动任务，等待清理和回调结束后释放运行时。

### 2.2 模块接口与依赖关系

#### 2.2.1 模块依赖边界

核心库通过 C ABI 对外提供服务，模块内部的 C++ 类型不通过 DLL 导出。

| 模块 | 提供的接口或服务 | 直接依赖 |
| --- | --- | --- |
| 接口适配 | `bm_*` 导出函数 | 备份、还原与验证，自动化备份，任务控制 |
| 备份、还原与验证 | `IOperations`、`IBackup` | 打包与解包，文件系统适配，任务控制 |
| 自动化备份 | `IAutomation` | 备份服务，文件系统适配，任务控制 |
| 打包与解包 | `IArchive` | 文件系统适配，压缩与加密 |
| 压缩与加密 | `ICodec` | OpenSSL EVP |
| 文件系统适配 | `IFileSystem` | Windows API |
| 任务控制 | 备份互斥、进度反馈与取消控制 | C++ 标准库的线程同步与计时功能 |

**共享定义**

各模块共享错误类型 `Error`、`ErrorCode` 和字节流接口 `IByteSink`、`IByteSource`。打包与解包模块的文件端点和压缩与加密模块的转换装饰器实现同一组流接口。模块引用这些定义时只产生编译期依赖，无需创建共享服务实例。请求和结果类型由相应业务模块定义，BKM 二进制记录仅在打包与解包模块内部使用。

**任务上下文**

每次请求的进度报告器与取消标志共同构成任务上下文。业务服务通过 `progress` 和 `cancel` 参数传递所需对象。打包与解包模块复用请求的取消标志，业务服务依据已处理的字节数更新进度。压缩与加密操作由流管线按块驱动，管线在分块边界检查取消。读写器和编解码器均不申请任务槽，也不查询全局运行时。

#### 2.2.2 模块协作与扩展边界

归档格式、算法和筛选条件的选择由相应模块封装，业务服务通过稳定的接口组织处理流程。

| 变化范围 | 调用契约 | 扩展时需要保持的行为 |
| --- | --- | --- |
| 归档格式 | `ArchiveFactory` 创建读写器，业务层按 `ArchiveEntry` 读写条目 | 写入前检查格式能否保存所选条目类型、元数据和算法组合。无法表示时返回 `BM_ERR_UNSUPPORTED`，不得丢弃信息 |
| 压缩算法 | `CodecFactory` 创建 `CompressionCodec` 策略，按块压缩与解压 | 追加算法标识，保留原标识及解码行为 |
| 加密方案 | `CodecFactory` 创建 `Cipher` 策略，装饰器通过它处理字节流，格式实现保存并解析方案参数 | 保留旧方案的读取规则，拒绝无法识别的参数组合 |
| 筛选条件 | `FilterEngine` 组合各类条件的判断函数 | 保持排除优先、同类并集、异类交集及依赖补齐规则 |
| 数据流组合 | 归档读写器以装饰器模式组合 `IByteSink` 与 `IByteSource` 的实现 | 压缩和加密可独立启用。写入时先压缩再加密，读取时逆序处理，所有组合均须完成收尾校验 |
| 备份触发方式 | 调用 `BackupService::backup`，按结果处理忙碌、成功、失败和取消 | 共用任务互斥、归档提交和失败清理逻辑 |
| 只读归档操作 | 通过 `ArchiveReader::scan` 完成整包校验，可按条目接收描述和序号 | 读取器只返回通用统计，各业务服务自行组织结果 |

新增格式或算法时，更新对应工厂、格式支持范围和用户选项。旧调用方未提供新增字段时沿用原有默认值。兼容性测试覆盖旧归档的验证和还原、新归档的往返操作以及未知标识的拒绝路径。

**独立验证的扩展边界**

还原在写入前必须校验整包数据（FR-RS-01）。独立验证（FR-VF-01、FR-VF-02）复用归档读取器的格式解析、解密、解压和完整性校验能力。独立验证的业务逻辑集中在 `VerifyService` 和验证报告，接入范围包括 `bm_verify_execute`、图形界面验证页和命令行 `verify` 命令。备份写入流程、还原流程及归档格式均保持不变。

验证结论只针对本次读取的归档内容。还原始终执行自己的预检，并根据目标目录检查路径、引用关系和恢复条件。验证通过不保证归档可在指定目录中还原。

**共享状态与提交约束**

| 范围 | 设计约束 | 详细规则 |
| --- | --- | --- |
| 运行时 | `CoreRuntime` 统一管理共享服务，进程内只使用一个备份协调器。请求独占文件、进度和取消状态 | 3.2.1 |
| 备份 | 普通文件在同一句柄上分两遍读取。先计算条目校验值，再复核并写入。临时归档完整关闭后才原子提交 | 3.2.3、4.1.1 |
| 还原 | 在同一归档句柄上完成独立预检和还原。预检通过前不写入，写入失败则逆序回滚 | 3.2.5、4.1.2 |
| 自动化 | 调度与执行分线程，定时任务忙时跳过，实时任务合并变化并等待。只有新备份成功后才可淘汰旧归档 | 2.5.7、3.2.6 |

#### 2.2.3 核心库 C 接口

核心库以 C ABI 暴露 C++ 实现，解决名称修饰、ABI 兼容与异常传播问题。公开头文件为 `include/backup/core.h`，调用方统一使用 `#include <backup/core.h>`，头文件保护宏使用带命名空间的 `BACKUP_CORE_H`。接口遵循以下约定：

- 所有导出函数使用 `extern "C"` 与 `__cdecl` 调用约定，通过 `BM_API`（`__declspec(dllexport)` / `__declspec(dllimport)`）导出。
- 所有字符串均为 UTF-8；路径使用 Windows 长路径兼容的内部转换，调用方无需手动添加 `\\?\` 前缀。
- 可扩展选项与结果结构体首字段为 `uint32_t struct_size`，调用方填充自身大小，核心库据此判断字段可用性；新增字段只追加在末尾。
- 函数返回错误码 `int32_t`：`0` 表示成功，非 `0` 为错误码；失败时填写调用方提供的 `bm_error`（错误码与不超过 512 字节的中文错误信息）。错误码与错误信息均不包含密码。
- 核心库在 C 接口边界将异常转换为错误码。回调须快速返回，调用方负责拦截回调内部异常。
- 取消通过线程安全的取消句柄实现：任务执行线程把句柄传入 `bm_*_execute`，其他线程调用 `bm_cancel_request` 请求取消。

**内存所有权与回调**

| 对象 | 所有权与有效期 |
| --- | --- |
| 输入参数 | 调用方持有至调用返回。后台任务在启动返回前复制所需配置和字符串，回调上下文单独管理 |
| 固定输出 | 调用方提供结果结构体及 `bm_error`，核心库仅写入结构体大小允许的字段。`bm_version()` 返回库持有的只读字符串，卸载前有效 |
| 动态输出 | 归档路径、警告、回滚报告、任务列表和日志等由核心库分配。调用方将动态字段初始化为空，成功或失败后均对每个非空顶层动态字段调用一次 `bm_free`。列表和报告连同内部字符串整体释放，不单独释放子项 |
| 不透明句柄 | 取消句柄在执行和取消请求均结束后调用 `bm_cancel_destroy`。实时会话标识在 `bm_realtime_stop` 成功后失效。两者均不传给 `bm_free` |

`bm_progress` 只在本次回调期间有效。调用方持有 `user_data`，同步 `bm_*_execute` 在执行线程回调，返回后即可释放上下文。实时备份由会话工作线程串行回调，启动失败返回或停止成功返回后不再回调，此时方可释放上下文。停止失败时保留上下文，禁止在回调内同步停止自身会话。

**公开类型与取消操作**

```c
typedef struct bm_error {
    int32_t code;
    char message[512];
} bm_error;

typedef struct bm_cancel bm_cancel;
typedef bm_cancel* bm_cancel_t;

typedef struct bm_progress {
    int32_t phase;              /* 0 校验 1 扫描 2 写入 3 还原 4 验证 5 清理 */
    uint64_t processed_bytes;
    uint64_t total_bytes;
    char current_path[260];     /* 当前条目相对路径，UTF-8，可截断 */
} bm_progress;

typedef void (*bm_progress_fn)(const bm_progress* info, void* user_data);

BM_API const char* bm_version(void);
BM_API bm_cancel_t bm_cancel_create(void);
BM_API void bm_cancel_request(bm_cancel_t handle);
BM_API void bm_cancel_destroy(bm_cancel_t handle);
BM_API void bm_free(void* data);
```

导出函数：

| 函数 | 功能 |
| --- | --- |
| `bm_version` | 返回核心库语义版本号字符串 |
| `bm_cancel_create` / `bm_cancel_request` / `bm_cancel_destroy` | 创建、请求取消、销毁取消句柄 |
| `bm_free` | 释放核心库返回的动态结果，空指针无操作。禁止跨库使用 `free` 或 `delete` |
| `bm_backup_execute` | 执行一次备份；输入 `bm_backup_options`（源目录、归档路径、覆盖策略、压缩算法、可选密码与筛选条件），返回 `bm_backup_result`（归档路径、条目数、数据字节数） |
| `bm_restore_execute` | 执行一次还原；输入 `bm_restore_options`（归档路径、目标目录、可选密码、元数据恢复模式），返回 `bm_restore_result`（恢复文件数、目录数、链接数、元数据警告列表、失败或取消时的回滚报告） |
| `bm_verify_execute` | 只读验证归档；输入 `bm_verify_options`（归档路径与可选密码），返回 `bm_verify_result`（是否有效、条目数、压缩算法、是否加密、出错条目与原因） |
| `bm_schedule_create` / `bm_schedule_update` / `bm_schedule_remove` / `bm_schedule_list` | 创建、修改、删除、查询定时任务；创建返回任务 UUID，查询返回配置版本号，增删改提交预期版本并返回新版本。配置结构不含密码字段 |
| `bm_schedule_set_secret` | 为指定定时任务设置当前进程内存中的会话密码，不落盘 |
| `bm_scheduler_start` / `bm_scheduler_stop` | 启动与停止定时调度与执行线程；启动时加载 `schedules.ini` |
| `bm_realtime_start` | 校验实时配置并启动监测，返回不透明会话标识；可附带自动备份的进度回调 |
| `bm_realtime_stop` | 停止指定实时会话并等待监测及会话工作线程退出 |
| `bm_execution_log_recent` | 查询最近的自动备份执行记录，供界面展示 |

错误码定义：

| 错误码 | 值 | 含义 | 典型场景 |
| --- | --- | --- | --- |
| `BM_OK` | 0 | 成功 | 操作完成 |
| `BM_ERR_INVALID_ARG` | 1 | 参数非法 | 必填路径为空、周期或保留策略非法、筛选条件格式错误 |
| `BM_ERR_NOT_FOUND` | 2 | 目标不存在 | 源目录、归档、目标路径不存在 |
| `BM_ERR_IO` | 3 | 读写或权限错误 | 无法读取文件、写入失败、磁盘空间不足、创建链接失败 |
| `BM_ERR_FORMAT` | 4 | 归档格式错误 | 魔数错误、头部或条目头损坏、路径非法、尾随数据、引用缺失或循环 |
| `BM_ERR_PASSWORD` | 5 | 密码错误或密文无法解密 | 解密填充校验失败、密码错误 |
| `BM_ERR_INTEGRITY` | 6 | 数据完整性校验失败 | 条目 CRC 不符、全局 SHA-256 不符、解压数据长度不符 |
| `BM_ERR_CONFLICT` | 7 | 资源冲突 | 配置版本过期、目标归档已存在且策略为报错、目标目录非空、引用目标被显式排除 |
| `BM_ERR_UNSUPPORTED` | 8 | 不支持的条目或平台能力 | 未知格式版本或算法、归档包含平台不支持的条目类型、无法恢复的元数据（严格模式） |
| `BM_ERR_CANCELLED` | 9 | 用户取消 | 调用 `bm_cancel_request` 后任务中止 |
| `BM_ERR_BUSY` | 10 | 任务忙碌 | 调度器已被其他进程占用，或备份任务忙且当前请求不能排队 |
| `BM_ERR_FILTER_EMPTY` | 11 | 筛选结果为空 | 没有条目满足筛选条件 |
| `BM_ERR_INTERNAL` | 12 | 内部错误 | 内存分配失败或未预期异常 |

#### 2.2.4 界面与核心库交互

- 图形界面通过 `CoreClient` 调用 C 接口：每次任务创建独立的取消句柄，在独立 `QThread` 中调用 `bm_backup_execute`、`bm_restore_execute`、`bm_verify_execute` 等阻塞函数；进度回调把 `bm_progress` 转换为 Qt 信号（队列连接）发送到界面线程更新 `TaskProgressDialog`，任务结束后发送结果信号。
- `CoreClient` 调用取消接口时只调用 `bm_cancel_request`，不阻塞等待；核心库在分块边界检查取消标志并清理临时文件或回滚后返回 `BM_ERR_CANCELLED`。
- 定时任务与实时备份通过 C 接口配置与启停，运行在核心库后台线程；实时进度回调先复制参数，再通过 Qt 队列信号更新界面，后台线程不得访问控件。界面通过定时刷新或轮询执行日志展示自动备份结果。
- 命令行程序直接调用相同 C 接口，不经过图形界面封装；密码通过隐藏交互输入或标准输入读取后传入选项结构，进程结束前清零。

### 2.3 界面设计

#### 2.3.1 图形界面设计

图形界面采用单主窗口加左侧导航的布局，主窗口标题为“BackupMaster 数据备份与还原”，窗口内分为导航区和内容区，任务执行时弹出或内嵌 `TaskProgressDialog`。

页面组成：

| 页面 | 主要控件与操作 | 说明 |
| --- | --- | --- |
| 备份页 | 源目录选择框、归档保存位置选择框、筛选按钮、压缩算法下拉框（无 / RLE / Huffman / LZ77）、加密密码与确认密码输入框、覆盖策略下拉框（唯一命名 / 覆盖 / 冲突报错）、开始备份按钮 | 默认源目录为空时禁用“开始备份”；默认覆盖策略为“生成唯一文件名”；勾选加密后才启用密码框；点击“开始备份”打开进度对话框 |
| 筛选对话框 | 包含/排除路径列表、文件类型复选框（普通文件、目录、软链接、硬链接、管道、设备、套接字）、名称通配符列表、修改时间起止、文件大小起止、属主 SID/名称输入 | 由备份页“筛选”按钮打开；空白条件表示不限制；确认后生成筛选条件并显示已启用标记 |
| 还原页 | 归档文件选择框、目标目录选择框、解密密码框（归档加密时启用）、元数据恢复模式（不恢复 / 默认 / 严格）、开始还原按钮 | 目标目录不存在或为空才允许还原；默认模式为“默认”；还原完成后显示成功摘要与元数据警告列表 |
| 验证页 | 归档文件选择框、解密密码框、开始验证按钮 | 只读操作，不修改归档；结果区显示条目数、压缩算法、是否加密或出错条目与原因 |
| 定时备份页 | 任务列表、任务配置区（名称、源目录、归档目录、文件名前缀、周期、首次执行时间、压缩、筛选、覆盖策略、保留份数、保留天数、启用开关、加密复选框与密码框）、新建/保存/删除按钮 | 任务列表显示下次执行时间与启用状态；密码只保存在内存中并提示“重启程序后需重新输入” |
| 实时备份页 | 监视目录选择框、归档目录选择框、文件名前缀、压缩与筛选选项、开启/停止按钮、状态标签 | 状态标签显示“未开启 / 监测中 / 备份中 / 已停止”；开启失败时显示原因并保持未开启 |

主流程交互：

1. 用户在备份页选择待备份目录与归档保存位置，点击“开始备份”。
2. 进度对话框显示当前阶段（扫描、写入、收尾）、进度条、当前路径与取消按钮；完成后显示成功提示与归档路径，失败时显示错误原因且不留下未完成归档。
3. 用户在还原页选择归档与目标目录（归档加密时输入密码），点击“开始还原”，进度对话框显示校验与恢复阶段；完成后显示恢复数量，元数据部分失败时列出警告条目与原因。
4. 备份归档覆盖确认：当用户选择“覆盖”策略或不使用唯一命名且目标已存在时，界面弹出确认对话框，用户确认后才继续；取消则不发起备份。

界面规则：

- 所有按钮、标签、提示与错误信息均为中文；错误提示说明出错对象、原因与处理建议，不显示密码、密钥或内部堆栈。
- 密码输入框设置 `QLineEdit::Password` 掩码，不提供明文查看；切换页面或任务结束后清空内存中的密码副本。
- 备份、还原、验证、定时任务保存与实时启停操作执行期间禁用会引发冲突的按钮，避免重复提交。
- 关闭主窗口时先确认是否退出。确认后停止自动触发，向活动的手动任务请求取消，在后台等待清理与自动任务结束。所有回调停止后再销毁界面对象。

#### 2.3.2 命令行界面设计

命令行程序 `backup-master.exe` 提供与图形界面一致的处理规则，命令格式如下：

| 命令 | 用法 | 说明 |
| --- | --- | --- |
| `backup` | `backup-master backup --source <目录> --archive <文件> [--overwrite unique\|replace\|fail] [--compress none\|rle\|huffman\|lz77] [--password-stdin] [--filter <选项>]` | 执行一次备份；默认 `--overwrite unique`、`--compress none` |
| `restore` | `backup-master restore --archive <文件> --dest <目录> [--metadata none\|best-effort\|strict] [--password-stdin]` | 执行一次还原；默认 `--metadata best-effort` |
| `verify` | `backup-master verify --archive <文件> [--password-stdin]` | 只读验证归档 |
| `schedule` | `backup-master schedule add\|update\|remove\|list\|run [...]` | 管理定时任务配置；`run` 在前台运行调度器，按 Ctrl+C 停止 |
| `realtime` | `backup-master realtime run --watch <目录> --archive-dir <目录> [...]` | 在前台开启实时监测，按 Ctrl+C 停止（对应停止实时备份） |
| `version` / `help` | `backup-master version`、`backup-master help` | 输出版本或用法说明 |

筛选选项通过重复参数传入：`--include-path`、`--exclude-path`、`--type`、`--name`、`--after`、`--before`、`--min-size`、`--max-size`、`--owner`，语义与图形界面筛选对话框一致（同类条件取并集，不同类条件取交集，排除优先）。

命令行约定：

- 密码只能通过无回显交互提示或 `--password-stdin` 从标准输入提供，禁止作为命令行参数明文传递；输出、日志与错误信息不回显密码。
- 标准输出与标准错误均为 UTF-8 中文信息；错误信息写入标准错误并包含出错对象与原因。
- 退出码：`0` 表示成功；`2` 表示参数错误（命令行语法错误、缺少必填参数或 `BM_ERR_INVALID_ARG`）；`1` 表示运行或校验错误（其余错误码，包括 `BM_ERR_CANCELLED`）。
- 备份与还原过程中在标准错误输出阶段与百分比进度；还原存在元数据警告时仍返回成功退出码，并在标准错误列出警告条目与原因。回滚不完整时，GUI 结果区与 CLI 标准错误均列出原始失败或取消结果、残留路径及原因。

### 2.4 备份文件格式设计

#### 2.4.1 整体结构

归档为单个 `.bkm` 文件，所有整数字段采用小端字节序，路径与文本为 UTF-8，固定宽度字段无对齐填充。文件由固定 128 字节归档头和存储负载组成：

```text
+----------------------------------------------------------+
| ArchiveHeader（128 字节，明文）                           |
| 魔数、版本、标志、压缩算法、分块大小、条目数、长度、        |
| IV、盐值、KDF 迭代次数、全局负载 SHA-256、头部 CRC-32      |
+----------------------------------------------------------+
| StoredPayload                                            |
|   逻辑条目负载（条目头 + 元数据 + 条目数据顺序拼接）        |
|   → [启用压缩] 按 chunkSize 分块并写入分块头与压缩体        |
|   → [启用加密] 对整个压缩/原始流做 AES-256-CBC + PKCS#7     |
+----------------------------------------------------------+
```

格式要点：

- 归档不写入源目录绝对路径，条目路径均为相对源目录根目录的 UTF-8 路径，以 `/` 分隔；根目录本身不写入条目。
- 不压缩时 `compressionAlgo = 0`、`chunkSize = 0`。启用压缩时将逻辑负载按 `chunkSize`（默认 1 MiB）分块压缩。
- 加密作用于上一步的输出，即压缩分块流或未压缩的逻辑负载。未加密时直接存储该输出，`iv`、`salt` 和 `kdfIterations` 均清零。
- 归档头只包含结构元数据、密码学参数与校验值，不包含路径、文件名、元数据或文件内容；加密归档的全部条目信息与数据均在密文负载中。
- 文件总长度必须严格等于 `128 + storedSize`，存在尾随数据或长度不足均判为格式错误。

#### 2.4.2 归档头

`BkmArchiveWriter` 写入 BKM v2 归档，`BkmArchiveReader` 支持 v1 和 v2。两个版本的归档头均为 128 字节，偏移 9 的含义随版本变化。读取器先检查魔数和版本，再按对应布局解析，遇到未知版本时拒绝读取。

| 偏移 | 长度 | 类型 | 字段 | 说明 |
| --- | --- | --- | --- | --- |
| 0 | 4 | `char[4]` | `magic` | 固定为 `BKMA` |
| 4 | 2 | `uint16` | `formatVersion` | 写入 `2`，读取支持 `1`、`2` |
| 6 | 2 | `uint16` | `flags` | bit0：启用压缩；bit1：启用加密；其余位必须为 0 |
| 8 | 1 | `uint8` | `compressionAlgo` | `0` 无压缩、`1` RLE、`2` Huffman、`3` LZ77 |
| 9 | 1 | `uint8` | `cipherAlgo` | v2 中 `0` 表示未加密，`1` 表示 AES-256-CBC；v1 中为保留字节，必须为 0 |
| 10 | 2 | `uint16` | `reserved1` | 必须为 0 |
| 12 | 4 | `uint32` | `chunkSize` | 压缩分块逻辑上限，默认 1 MiB；未压缩时为 0 |
| 16 | 8 | `uint64` | `entryCount` | 条目总数 |
| 24 | 8 | `uint64` | `plaintextSize` | 逻辑条目负载总字节数（未压缩明文） |
| 32 | 8 | `uint64` | `storedSize` | 存储负载字节数（加密时为密文长度） |
| 40 | 16 | `uint8[16]` | `iv` | AES-CBC 初始向量；未加密时全 0 |
| 56 | 16 | `uint8[16]` | `salt` | PBKDF2 随机盐值；未加密时全 0 |
| 72 | 4 | `uint32` | `kdfIterations` | PBKDF2 迭代次数（默认 200000）；未加密时为 0 |
| 76 | 4 | `uint32` | `reserved2` | 必须为 0 |
| 80 | 32 | `uint8[32]` | `payloadHash` | 逻辑条目负载（未压缩、未加密明文）的 SHA-256 |
| 112 | 4 | `uint32` | `headerCrc32` | 覆盖偏移 0～111 字节的 CRC-32 |
| 116 | 12 | `uint8[12]` | `reserved3` | 必须为 0 |

归档头写入与校验规则：

- 打开新归档时先写入头部占位（含最终参数与随机 IV/盐值），负载写完后定位回文件开头回填 `entryCount`、`plaintextSize`、`storedSize`、`payloadHash` 与 `headerCrc32`，刷新并关闭后再提交重命名。
- v1 的加密标志决定是否使用 AES-256-CBC。v2 的加密标志必须与 `cipherAlgo` 一致，压缩标志必须与 `compressionAlgo` 一致。标志冲突或保留位非零返回 `BM_ERR_FORMAT`，未知版本或算法返回 `BM_ERR_UNSUPPORTED`。
- `cipherAlgo = 1` 时，IV 和盐值各占 16 字节，密钥派生迭代次数由 `kdfIterations` 指定。加密参数布局变化时须分配新的格式版本并保留旧版解析规则。版本转换由 BKM 读写器负责。
- 读取时校验字段范围、头部 CRC 和文件长度，使用防溢出的长度运算。校验失败返回 `BM_ERR_FORMAT`。
- 加密参数：密钥由用户密码经 PBKDF2-HMAC-SHA-256（迭代 `kdfIterations` 次、`salt` 16 字节、输出 32 字节）派生；`iv` 由 `RAND_bytes` 随机生成且每次加密不同；归档不保存密码与密钥。
- `payloadHash` 和 `dataCrc32` 用于检查内容一致性及定位损坏。BKM v1 和 v2 均不提供带密钥的归档认证。

#### 2.4.3 条目记录

逻辑条目负载由 `entryCount` 个条目记录顺序拼接而成，每个条目由固定 30 字节条目头、可变长路径/元数据/扩展字段与条目数据区组成：

| 偏移 | 长度 | 类型 | 字段 | 说明 |
| --- | --- | --- | --- | --- |
| 0 | 1 | `uint8` | `entryType` | 条目类型：`1` 普通文件、`2` 目录、`3` 软链接、`4` 硬链接、`5` 管道、`6` 设备、`7` 套接字 |
| 1 | 1 | `uint8` | `flags` | 软链接：bit0 表示目标为目录，bit1 表示目录联接（Junction）；其余类型为 0 |
| 2 | 4 | `uint32` | `pathLen` | 路径字节数，取值 1～65535 |
| 6 | 8 | `uint64` | `dataLen` | 条目数据区字节数 |
| 14 | 4 | `uint32` | `metaLen` | 元数据字节数，取值 0～65535 |
| 18 | 4 | `uint32` | `extraLen` | 类型扩展字段字节数，取值 0～65535 |
| 22 | 4 | `uint32` | `dataCrc32` | 条目数据区的 CRC-32（IEEE 802.3 反射多项式） |
| 26 | 4 | `uint32` | `headerCrc32` | 覆盖条目头前 26 字节 + 路径 + 元数据 + 扩展字段的 CRC-32 |
| 30 | `pathLen` | `char[]` | `path` | 相对路径，UTF-8，以 `/` 分隔 |
| — | `metaLen` | `uint8[]` | `metadata` | 元数据记录 |
| — | `extraLen` | `uint8[]` | `extra` | 类型扩展字段 |
| — | `dataLen` | `uint8[]` | `data` | 条目数据区 |

路径规则：

- 路径必须为相对路径：不能为空，不能以 `/` 开头，不能包含盘符、UNC 前缀、`\`、`:`、NUL、控制字符或 `.`、`..` 路径分量；单个分量不能以空格或点结尾，不能是 Windows 保留设备名（`CON`、`PRN`、`AUX`、`NUL`、`COM1`～`COM9`、`LPT1`～`LPT9` 及其带扩展名形式）。
- 路径总长度上限 65535 字节；读取时若任一路径不合法、重复（按 Windows 大小写不敏感比较）或越出目标根目录，判定为格式错误并拒绝整个归档。
- 条目输出顺序为先序遍历：先输出目录条目，再输出其子条目，同层按名称升序排列，保证父目录先于子项。

各条目类型的字段含义：

| 条目类型 | `data` 内容 | `flags` / `extra` | 平台支持与恢复方式 |
| --- | --- | --- | --- |
| 普通文件 | 文件原始字节，`dataLen` 为真实文件大小 | 无 | Windows 支持；流式按真实大小写出，不做块补齐 |
| 目录 | 空，`dataLen = 0` | 无 | Windows 支持；创建目录，目录元数据在内容恢复后逆序应用 |
| 软链接 | 链接目标路径字符串（UTF-8，保持原样） | bit0 目标为目录；bit1 目录联接 | Windows 支持；普通符号链接用 `CreateSymbolicLinkW`，目录联调用重解析点方式创建；权限不足按错误处理 |
| 硬链接 | 指向的第一个已归档普通文件的相对路径 | 无 | Windows 支持；恢复时在目标文件已存在后调用 `CreateHardLinkW` 创建链接关系，不复制数据 |
| 管道 | 空 | 预留 | Windows 目录树中无对应文件系统条目，扫描不产生；归档中出现时还原报告不支持（`BM_ERR_UNSUPPORTED`） |
| 设备 | 空 | `{deviceType u8, major u32, minor u32}` | 同管道，格式预留并由不支持平台报告错误 |
| 套接字 | 空 | 预留 | 同管道 |

元数据记录（`metadata` 字段）布局：

| 偏移 | 长度 | 类型 | 字段 | 说明 |
| --- | --- | --- | --- | --- |
| 0 | 1 | `uint8` | `metaVersion` | 元数据格式版本为 `1` |
| 1 | 8 | `int64` | `creationTime` | 创建时间（Windows FILETIME，UTC 100 ns） |
| 9 | 8 | `int64` | `lastWriteTime` | 最后修改时间 |
| 17 | 8 | `int64` | `lastAccessTime` | 最后访问时间 |
| 25 | 8 | `int64` | `changeTime` | 变更时间 |
| 33 | 4 | `uint32` | `attributes` | Windows 文件属性位 |
| 37 | 2 | `uint16` | `ownerSidLen` | 属主 SID 字符串字节数 |
| 39 | 2 | `uint16` | `groupSidLen` | 主组 SID 字符串字节数 |
| 41 | 4 | `uint32` | `daclLen` | 自相对安全描述符字节数 |
| 45 | `ownerSidLen` | `char[]` | `ownerSid` | 属主 SID 字符串（如 `S-1-5-21-...`），UTF-8 |
| — | `groupSidLen` | `char[]` | `groupSid` | 主组 SID 字符串，UTF-8 |
| — | `daclLen` | `uint8[]` | `dacl` | 含 DACL 的自相对安全描述符二进制数据 |

元数据规则：

- 采集通过 Win32 安全接口读取属主 SID、主组 SID 与自相对安全描述符（含 DACL），时间通过文件时间接口读取，属性通过文件属性接口读取；无法读取的属性不伪造，记录为默认值。
- 恢复属主与 DACL 使用 Win32 安全接口设置，时间使用 `SetFileTime`，属性使用 `SetFileAttributesW`；读取只读属性后再写入内容的条目在恢复内容前临时清除只读属性，最后按归档值恢复。
- 元数据恢复模式：`none` 不恢复元数据；`best-effort`（默认）逐条目尝试，失败条目收集为警告并继续；`strict` 任一必需元数据恢复失败即回滚本次还原并返回错误。

#### 2.4.4 压缩分块与加密封装

启用压缩时，逻辑条目负载被顺序切成不超过 `chunkSize` 的分块，每个分块独立压缩并带有 12 字节分块头：

| 偏移 | 长度 | 类型 | 字段 | 说明 |
| --- | --- | --- | --- | --- |
| 0 | 4 | `uint32` | `rawSize` | 本块压缩前字节数，取值 1～`chunkSize` |
| 4 | 4 | `uint32` | `storedSize` | 本块压缩体字节数，取值 ≥ 1 |
| 8 | 1 | `uint8` | `mode` | `0` 原始存储（未压缩体）；`1` 压缩体 |
| 9 | 3 | `uint8[3]` | `reserved` | 必须为 0 |

分块封装规则：

- 压缩器先尝试用所选算法压缩本块；若压缩体长度不小于原始长度，则 `mode = 0`，`storedSize = rawSize`，直接保存原始字节，避免负压缩。
- 每个分块独立解码，解码所需信息（如 Huffman 频率表）保存在压缩体内部；分块压缩体格式见 2.5.1～2.5.3。
- 解压时逐块校验：`rawSize` 不得为 0 或超过 `chunkSize`，`storedSize` 不得越界，`mode` 只能为 0 或 1，解码输出必须恰好等于 `rawSize`；所有分块累计输出必须恰好等于归档头的 `plaintextSize`，且分块流不得有剩余数据。
- 加密作用于整个分块压缩流（未压缩时为整个逻辑负载）：使用 AES-256-CBC 与 PKCS#7 填充，CBC 链在分块之间连续，尾块总是带填充（明文长度为 16 的倍数时追加一整块 16 字节的 `0x10`）。`storedSize` 为密文长度，必为 16 的倍数。
- 解密时逐段输出数据交给下游，收尾时校验并去除填充。填充错误返回 `BM_ERR_PASSWORD`，全局散列不符返回 `BM_ERR_INTEGRITY`。尚未完成收尾时不得判定归档有效。
- 加密归档的尾随数据与截断通过文件长度与 `storedSize` 比较、PKCS#7 校验、分块长度校验与全局散列校验综合检测。

写入与读取数据流：

| 阶段 | 写入顺序 | 读取顺序 |
| --- | --- | --- |
| 1 | 逻辑条目头、元数据、数据 | 归档头校验 |
| 2 | 全局 SHA-256 更新（明文） | AES-256-CBC 解密（如启用） |
| 3 | 分块压缩（如启用） | 分块解压（如启用） |
| 4 | AES-256-CBC 加密（如启用） | 逐条目解析、CRC-32 校验与全局 SHA-256 更新 |
| 5 | 写入临时归档文件 | 校验 `entryCount`、`plaintextSize` 与 `payloadHash` |

### 2.5 核心算法设计

#### 2.5.1 RLE 压缩算法

RLE 采用 PackBits 风格字节游程编码，面向单个分块独立执行：

- 编码体由控制字节与数据字节组成。控制字节 `n` 取值语义：
  - `0`～`127`：随后 `n + 1` 个字节为字面量（复制输出 1～128 字节）。
  - `129`～`255`：随后 1 个字节重复 `257 - n` 次（输出 2～128 字节）。
  - `128`：保留值，编码器不产生，解码器遇到即判定压缩数据非法。
- 编码器扫描输入，连续相同字节长度 ≥ 3 时输出重复段（每次最多 128 字节），其余字节合并为字面量段（每次最多 128 字节）；动态规划或贪心保证任何输入都可编码，最坏膨胀不超过原始大小的 2 倍，由分块封装层的 `mode = 0` 原始存储回退控制。
- 解码器每次操作前检查输出长度不得超过分块 `rawSize`，读取数据不得越界；输入耗尽时输出必须恰好等于 `rawSize`，否则返回 `BM_ERR_INTEGRITY`。

#### 2.5.2 Huffman 压缩算法

Huffman 编码按分块对字节值 0～255 统计频率，支持任意二进制数据：

1. 统计 256 个字节值的出现频次。
2. 仅将非零频率的叶节点按字节值升序入堆。所有节点按创建顺序连续编号。最小堆依次按频率、子树最小字节值、创建序号升序比较。每轮先取左子节点，再取右子节点，父节点取频率之和及两个子树最小字节值中的较小者，创建后入堆。编码和解码采用相同规则。
3. 从根到叶得到各符号码长，采用规范 Huffman 码分配码字：按（码长升序、符号值升序）排序，首个码字为 0，后续码字按 `code = (code + 1) << (len - prevLen)` 递推；仅有一个符号出现时，该符号码长取 1、码字为 0。
4. 压缩体格式：256 个 `uint32` 频率表（1024 字节）+ `uint64` 有效编码位数 `bitLength` + 按最高位优先（MSB first）打包的编码字节；末字节不足 8 位的补零，解码器忽略且不解析超出 `bitLength` 的填充位。
5. 编码位数按位累计，不保存 `'0'`/`'1'` 字符串；解码器由频率表按相同规则重建树与规范码，读取恰好 `bitLength` 位并逐符号输出，输出必须恰好等于 `rawSize`，频率表总和必须等于 `rawSize`。

#### 2.5.3 LZ77 压缩算法

LZ77 在单个分块内进行滑动窗口压缩，窗口不跨分块以便独立解码：

- 参数：滑动窗口 32 KiB（32768 字节），最小匹配长度 3，最大匹配长度 258；光标从块首向后移动，只引用光标之前已输出数据。
- 匹配查找：使用 3 字节散列链维护候选位置，在窗口内寻找最长匹配；长度相同时优先选择距离更近的匹配，保证编码确定。未找到 ≥ 3 的匹配时输出字面量。
- 编码格式：若干组构成，每组以 1 个控制字节开始，按最低位优先（LSB first）使用 8 个标志位：
  - 标志位 0：后跟 1 字节字面量；
  - 标志位 1：后跟 2 字节小端距离 `distance`（取值 1～32768）与 1 字节 `length - 3`（取值 0～255，对应匹配长度 3～258）。
  - 达到 `rawSize` 时立即结束，最后一组未使用的标志位不再解释。
- 解码校验：每个标志位读取不得越过分块压缩体边界；`distance` 不得大于当前已输出字节数；匹配复制不得越过 `rawSize`；解码结束输出必须恰好等于 `rawSize`，输入剩余字节不得多于最后标志组的有效位（即压缩体精确耗尽），否则返回 `BM_ERR_INTEGRITY`。

#### 2.5.4 AES-CBC 加密与散列校验算法

- 密钥派生：使用 OpenSSL `EVP_KDF` 的 PBKDF2 实现（`PBKDF2-HMAC-SHA-256`），输入用户密码（UTF-8 字节）、归档头中的 16 字节随机盐值，迭代 `kdfIterations` 次（默认 200000），输出 32 字节 AES-256 密钥。盐值由 `RAND_bytes` 生成，每次加密随机。
- 加密：使用 EVP 高层接口初始化 `EVP_aes_256_cbc()`，采用默认 PKCS#7 填充；初始向量由 `RAND_bytes` 生成 16 字节随机值并写入归档头。`EVP_EncryptUpdate` 流式处理数据，`EVP_EncryptFinal_ex` 输出 PKCS#7 填充后的尾块：明文长度不是 16 的倍数时补足到块边界，每个填充字节等于填充字节数；长度恰为 16 的倍数时额外输出完整一块 16 字节的 `0x10`。
- 解密：`EVP_DecryptUpdate` 流式解出明文，`EVP_DecryptFinal_ex` 校验并去除填充；填充校验失败统一映射为 `BM_ERR_PASSWORD`。
- 散列与校验：读取时边解密、解压边对逻辑条目流计算 SHA-256 和条目 CRC-32。解密尾块处理、分块边界检查及全部校验通过后才报告成功。CRC-32 使用反射多项式 `0xEDB88320`，初值 `0xFFFFFFFF`，结果按位取反。
- 密钥与密码管理：派生密钥、密码副本与随机缓冲区存放在受限内存对象中，析构或使用完毕后调用 `OPENSSL_cleanse` / `SecureZeroMemory` 清零；任何情况下不写入磁盘、日志或错误信息。
- 解密、填充或完整性校验失败时中止流程。无法区分密码错误与数据损坏时报告“密码错误或归档已损坏”。还原预检通过前不向目标目录写入数据。

#### 2.5.5 目录遍历与筛选算法

目录遍历：

- 使用 Win32 目录枚举接口读取目录项，通过 `GetFileInformationByHandle` 获取文件大小、文件时间、属性、卷序列号与文件索引号；不通过路径字符串推断文件类型。
- 判断重解析点：带 `FILE_ATTRIBUTE_REPARSE_POINT` 的条目按重解析标签区分符号链接与目录联接，记录为软链接条目不进入其目标递归，避免目录循环；普通目录递归子项后回到父层，形成先序遍历输出。
- 硬链接识别：以 `（卷序列号，文件索引号）` 为键分组；组内首次出现的条目作为普通文件保存数据与元数据，后续相同文件标识的条目保存为硬链接，`data` 为首次出现条目的相对路径。
- 同层条目按名称升序（`CompareStringOrdinal` 序数比较）输出；源目录根自身不生成条目；根目录下的相对路径统一转换为 UTF-8 并以 `/` 分隔。
- 扫描期间在每读取一个条目与每个目录时检查取消标志并上报扫描进度；读取失败、无权限或遇到平台不支持的特殊条目时终止扫描并报告出错条目路径。

筛选算法：

- 每类条件由独立判断函数处理。条件分为路径、类型、名称、时间、尺寸、用户六类：同类条件之间取并集（满足任一即可），不同类条件之间取交集（全部满足），排除条件优先于包含条件。
- 判定顺序：先检查排除路径，命中即排除且记录为“显式排除”；再检查包含路径、类型集合、名称通配符（不区分大小写，`*` 匹配任意串、`?` 匹配单字符，匹配条目最后一级名称）、修改时间范围（闭区间）、普通文件尺寸范围（非普通文件不匹配尺寸条件）与属主 SID/名称。
- 结果为空时返回 `BM_ERR_FILTER_EMPTY`，不生成空归档。
- 依赖补齐：筛选结果确定后，自动补齐所有匹配条目的祖先目录条目（保证目录结构与父目录元数据可恢复）；对硬链接，若其引用目标被显式排除则返回 `BM_ERR_CONFLICT`，否则将不在结果中的目标条目自动纳入；对目标位于源目录树内的软链接，若引用目标被显式排除则返回 `BM_ERR_CONFLICT`，否则同样自动纳入目标条目，保证还原时引用目标存在；指向源目录树外的软链接按原样保存，不要求目标存在。
- 依赖补齐对硬链接目标与软链接目标闭包迭代至不再新增条目；补齐过程保持先序顺序与无重复路径。

#### 2.5.6 还原路径校验与恢复顺序

- 路径校验：逐条目按 2.4.3 规则校验相对路径；解析到目标目录后必须仍位于目标根目录内（按大小写不敏感比较与最终规范化路径判断）；拒绝重复路径、与已存在条目大小写冲突的路径以及任一父路径为符号链接/重解析点的组合。
- 引用校验：硬链接目标必须存在于恢复计划中且类型为普通文件，目标缺失、类型不符或引用成环返回 `BM_ERR_FORMAT`；软链接目标若解析后位于恢复目标树内，则其目标条目必须存在于计划中且链接引用链不得成环，否则返回 `BM_ERR_FORMAT`；指向树外的绝对路径或相对路径按原样创建链接本身。
- 恢复顺序分阶段执行：
  1. 按深度从浅到深创建全部目录；
  2. 顺序恢复普通文件（流式写入、边写边校验条目 CRC）；
  3. 创建软链接与当前平台支持的特殊文件；
  4. 创建硬链接（此时目标普通文件已存在）；
  5. 按深度从深到浅应用目录元数据，避免创建子项改变目录时间。
- 回滚：`RestoreGuard` 仅登记本次创建的对象，包括新建的目标根目录。失败或取消时先关闭写入句柄，再逆序清理，链接只删除链接本身，目录仅在为空时删除。清理失败的处理见 2.6。成功提交后清空记录。

#### 2.5.7 定时调度、实时监测与归档淘汰算法

**配置与调度器互斥**

- `ScheduleStore` 与 `BackupScheduler` 分别使用配置和调度器两个 Windows 命名互斥量。名称使用 `Global\` 前缀并包含当前用户 SID，同一用户的 GUI 与 CLI 共用。配置锁只保护配置访问，调度器锁由调度线程启动时取得，待工作线程结束后由调度线程在退出前释放。两者均不改变进程内备份槽的范围。
- `ScheduleStore::load()` 在配置锁内读取配置和版本号。`save(configs, expectedRevision)` 在锁内重读版本，版本不符返回 `BM_ERR_CONFLICT`。匹配时将配置和递增的版本号写入同目录临时文件，原子替换成功后才发布新快照。提交失败保留原文件。配置锁内不执行备份或淘汰。
- 保存后唤醒本进程调度线程。调度线程等待至下次触发点或配置轮询时刻，取较早者，并在分派前再次核对版本。版本变化时按任务 ID 合并配置，未变任务保留触发时间，新增或改期任务重算，停用或删除的任务不再分派，删除或更改加密设置时清除对应会话密码。读取失败时记录错误、暂停分派并重试。已交接的备份继续使用原快照，淘汰前若任务已删除、配置已改变或无法核实则跳过淘汰。

定时调度：

- `BackupScheduler` 启动后从 `ScheduleStore` 加载任务，计算每个启用任务的 `nextRunTime`；已过期的 `nextRunTime` 不补跑，按周期计算下一个晚于当前时间的触发点。
- 任务到期时先更新下一次执行时间，再将本次配置快照交给单个定时工作线程。前一次定时执行尚未结束时直接记录跳过，不积压任务。停止请求唤醒调度线程。执行备份和淘汰时不持有配置锁。
- 任务槽被占用时记录“跳过本次”，不排队；任务成功完成后调用 `RetentionManager` 淘汰旧归档；失败、取消或缺少加密会话密码时记录失败且不执行淘汰。

实时监测：

- `WindowsDirectoryWatcher` 打开监视目录句柄，使用 `ReadDirectoryChangesW` 重叠 I/O 在独立线程递归监听文件创建、修改、删除、重命名与属性变化，通过回调通知 `RealtimeBackupService::onChange`。
- 每个会话使用一个待处理标记和最后变化时间。监测回调在锁内更新二者并唤醒工作线程。静默窗口默认为 500 ms，连续事件重置计时。窗口结束后工作线程取走标记，释放锁，再调用备份服务。
- 执行期间的新事件单独保留。遇到 `BM_ERR_BUSY` 时恢复待处理标记，等待任务槽释放或停止通知，再检查静默窗口。失败时报告错误并继续监测。停止时丢弃未执行的变化，等待已开始的备份完成。

归档命名与淘汰：

- 创建定时任务时生成不可变的 `taskId`（UUID），随配置保存，删除后不复用。定时归档命名为 `<前缀>-<任务UUID>-yyyyMMdd-HHmmss.bkm`，实时归档省略任务 UUID。同秒重名时在扩展名前追加递增序号。手动备份使用指定路径。临时文件命名为 `.<目标名>.tmp-<进程号>-<序号>`，在目标目录内原子提交。
- 覆盖策略：`unique` 生成唯一名称；`replace` 仅在用户确认或命令显式指定后原子替换已有归档；`fail` 在目标已存在时返回 `BM_ERR_CONFLICT`。归档路径位于源目录内时一律拒绝。
- 淘汰范围限于当前归档目录。自文件名末尾解析时间、可选序号和完整 UUID，仅接受任务 ID 相符且有本任务成功提交记录的普通归档文件。执行记录保存任务 ID、归档路径及提交文件的卷标识和文件 ID，删除前通过同一文件句柄核对身份并执行删除。记录缺失、身份不符、链接或归属不明时跳过并记录原因。更改前缀不影响归属，删除任务不清理历史归档。
- 以成功提交顺序从新到旧排列，保护本次归档与最新有效归档。按 `maxCount` 和 `maxAgeDays` 从最旧项开始淘汰，记录每个删除失败项并继续处理其他候选项。

### 2.6 异常处理设计

异常处理按“尽早校验、失败不落痕、统一错误出口”的原则分层实施：

| 层次 | 异常场景 | 处理方式 | 错误码 |
| --- | --- | --- | --- |
| 参数校验 | 路径为空、源目录不可读、目标不可写、筛选或周期非法、目标归档冲突、目标目录非空 | 操作前拒绝执行，不创建临时文件，不修改磁盘 | `BM_ERR_INVALID_ARG`、`BM_ERR_NOT_FOUND`、`BM_ERR_CONFLICT` |
| 扫描与筛选 | 目录枚举失败、无权限、筛选为空、引用目标被显式排除 | 终止备份并上报出错条目 | `BM_ERR_IO`、`BM_ERR_FILTER_EMPTY`、`BM_ERR_CONFLICT` |
| 归档写入 | 读文件失败、写入失败、空间不足、压缩或加密失败 | 释放管线资源，关闭并删除临时归档，保留已有归档 | `BM_ERR_IO`、`BM_ERR_INTEGRITY` |
| 归档收尾 | 头部回填失败、重命名失败 | 删除临时文件，目标归档保持原状 | `BM_ERR_IO` |
| 用户取消 | 扫描、写入、读取、还原、验证过程中收到取消请求 | 在分块或条目边界中止，按对应阶段清理临时文件或回滚 | `BM_ERR_CANCELLED` |
| 验证 | 未知版本或算法、魔数或头部 CRC 错误、长度不符、尾随数据、解压失败、条目 CRC 或全局散列不符、密码错误 | 释放本次请求的读取器和只读句柄，报告原因及可定位的出错条目 | `BM_ERR_FORMAT`、`BM_ERR_INTEGRITY`、`BM_ERR_PASSWORD`、`BM_ERR_UNSUPPORTED` |
| 还原 | 归档预校验失败、路径非法、引用缺失或成环、链接创建失败、写入失败、严格模式元数据失败 | 写入前预校验；写入中失败调用 `RestoreGuard::rollback()` 清理本次创建内容 | `BM_ERR_*` 对应错误 |
| 回滚不完整 | 文件被占用、权限不足或目录非空 | 继续清理其他对象，`RollbackReport` 逐项记录残留路径与原因。通过 `bm_restore_result` 附带报告，`bm_error` 保留原始原因 | 原始错误码或 `BM_ERR_CANCELLED` |
| 还原元数据 | 默认模式下部分元数据无法恢复 | 跳过该条目元数据并加入警告列表，继续还原 | 返回成功并在结果中列出警告 |
| 自动化备份 | 定时任务配置非法、保存失败、任务槽占用、缺少会话密码、实时监测启动失败 | 保持原配置或原状态；自动执行失败记入日志并继续后续调度/监测 | `BM_ERR_*` 对应错误 |

实现约定：

- 内部错误统一使用 `Error` 异常类携带 `ErrorCode`、中文消息与出错对象上下文（条目路径或归档路径）；业务代码只抛出 `Error` 或标准库异常，不返回半成功状态。
- 各导出函数共用异常转换辅助函数，在接口边界使用 `try/catch` 统一转换：`Error` 转为对应错误码与消息，`std::bad_alloc` 与其他未知异常转为 `BM_ERR_INTERNAL`；保证异常不跨越动态库边界。
- 所有资源使用 RAII 封装：Win32 文件句柄、目录句柄、`EVP_CIPHER_CTX`、`EVP_MD_CTX`、`EVP_KDF_CTX`、临时文件与 `RestoreGuard` 均在析构时释放或清理；析构函数声明为 `noexcept`。
- 错误信息统一为中文 UTF-8，格式包含出错对象与原因（例如“还原条目 `docs/a.txt` 失败：磁盘空间不足”），不包含密码、密钥或内部堆栈；密码错误统一表述为“密码错误或归档已损坏”。
- 备份失败删除临时归档并保留已有归档。还原回滚不完整时明确提示残留项。验证不修改归档，所有操作均只读访问源目录。

### 2.7 构建与部署方法

#### 2.7.1 源码组织

核心库的七个模块统一编入 `backup_core.dll`。公开头文件 `include/backup/core.h` 声明 C 结构体、错误码、回调和 `bm_*` 函数。

```text
├── include/backup/core.h       核心库公开接口
├── src/
│   ├── api/                    接口适配
│   ├── core/
│   │   ├── operations/         业务操作
│   │   │   ├── backup/         备份
│   │   │   ├── restore/        还原
│   │   │   └── verify/         验证
│   │   ├── automation/         自动化备份与执行记录
│   │   ├── archive/            打包与解包
│   │   │   └── stream/         文件读写端点
│   │   ├── codec/              压缩与加密
│   │   │   ├── compress/       压缩算法
│   │   │   ├── crypto/         加密与校验
│   │   │   └── stream/         字节流转换装饰器
│   │   ├── filesystem/         文件系统适配
│   │   ├── task/               任务控制
│   │   └── common/             共享错误类型与字节流接口
│   ├── gui/                    图形界面
│   └── cli/                    命令行程序
└── tests/                      单元测试与集成测试
```

集成测试通过公开 C 接口调用核心库，内部类的单元测试直接编译被测模块源码。

#### 2.7.2 CMake 目标划分

使用单一根 `CMakeLists.txt` 组织四个目标：

| 目标 | 类型 | 源目录 | 链接依赖 | 输出 |
| --- | --- | --- | --- | --- |
| `backup_core` | 动态库（`SHARED`） | `src/core/`、`src/api/` | `OpenSSL::Crypto`、`kernel32`、`advapi32` | `backup_core.dll`、导入库 |
| `backup_master` | 可执行程序 | `src/cli/` | `backup_core` | `backup-master.exe` |
| `backup_master_gui` | 可执行程序（`WIN32`） | `src/gui/` | `backup_core`、`Qt6::Widgets` | `backup-master-gui.exe` |
| `backup_core_tests` | 可执行程序 | `tests/` | `backup_core`、`GTest::gtest_main` | `backup_core_tests.exe` |

构建配置：

- 全局设置 `CMAKE_CXX_STANDARD 17`、`CMAKE_CXX_STANDARD_REQUIRED ON`、`CMAKE_CXX_EXTENSIONS OFF`；MSVC 启用 `/W4 /permissive- /utf-8`，定义 `NOMINMAX` 与 `WIN32_LEAN_AND_MEAN`。
- `backup_core` 定义导出宏 `BM_BUILD_DLL`，对外包含目录为 `include/`；其他目标链接导入库并包含同一头文件。
- 使用 `vcpkg.json` 声明 `openssl` 与 `gtest` 依赖；通过 `VCPKG_ROOT` 与工具链文件接入。Qt 6 使用与工具链兼容的 MSVC x64 套件（v142 基线使用 Qt 6.5.3 MSVC 2019 x64），由 `CMAKE_PREFIX_PATH` 指向其 `lib/cmake` 所在目录。
- 默认预设 windows-msvc-debug 和 windows-msvc-release 使用 Visual Studio 16 2019 生成器、v142 和 x64 架构。扩展预设 windows-msvc2022-debug 和 windows-msvc2022-release 使用 Visual Studio 17 2022 生成器、v143 和 x64 架构。CMakePresets.json 将构建目录隔离在 `build/<工具集>/<预设名>/` 下。
- 测试目标通过 `enable_testing()` 与 `add_test` 注册，供命令行与 IDE 测试资源管理器发现。

#### 2.7.3 构建、测试与运行

设置 VCPKG_ROOT 和 CMAKE_PREFIX_PATH 后，在仓库根目录运行 scripts/check.ps1 完成默认双配置预检、构建与测试。使用 VS 2022 时指定 -Toolset v143。以下为默认 Release 单步命令。

```powershell
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release --output-on-failure
```

部署与运行：

- 发布目录包含 `backup-master-gui.exe`、`backup-master.exe`、`backup_core.dll`；使用 `windeployqt` 复制 Qt 运行库，并复制 OpenSSL 运行时库 `libcrypto-3-x64.dll` 到可执行文件同目录。
- 图形界面直接运行 `backup-master-gui.exe`；命令行运行 `backup-master.exe --help` 查看用法。
- 单元与集成测试由 `backup_core_tests.exe` 执行，覆盖编解码器往返与畸形输入、归档格式解析、筛选、路径校验、还原回滚与加密校验等核心逻辑。

## 3. 静态建模

### 3.1 系统对象模型

业务服务通过归档读写接口处理条目，具体读写器负责选择和组合编解码器。`CoreRuntime` 管理进程内共享服务，各次操作分别持有请求参数、文件句柄和处理状态。

#### 3.1.1 打包与解包对象模型

业务服务以 `ArchiveEntry` 表示文件、目录和链接，通过 `ArchiveWriter` 与 `ArchiveReader` 读写条目。`ArchiveFactory` 根据归档格式创建具体读写器。处理 BKM 归档时，`BkmArchiveWriter` 和 `BkmArchiveReader` 借助 `BkmFormat` 在统一条目与格式记录之间转换，使业务服务独立于 BKM 的字段布局。

![图 3-1 归档读写与 BKM 数据模型类图](diagrams/export/design-3-1.png)

- `BkmFormat` 提供无状态的编解码与校验操作。`ArchiveHeader` 描述整包信息，`EntryHeader` 以 `EntryType` 标识条目类型，并可包含一份 `MetadataRecord`。
- `BkmArchiveWriter` 组合文件端点、转换管线与散列计算器。`ArchiveReader` 基于逐条读取操作提供通用的整包扫描。
- `BackupOptions`、`RestoreOptions`、`VerifyOptions` 与 `FilterCriteria` 均为不可变请求参数，`BackupOptions` 关联本次备份的 `FilterCriteria`。

#### 3.1.2 备份管理对象模型

`BackupService` 统一管理备份任务的执行与归档提交。`DirectoryScanner` 负责发现源目录中的条目，`FilterEngine` 根据筛选条件和条目间的依赖确定备份范围。扫描与筛选只处理条目描述，写入归档时才读取普通文件内容。

![图 3-2 备份服务与扫描筛选类图](diagrams/export/design-3-2.png)

- `BackupService` 通过 `TaskCoordinator` 申请备份任务槽，使用 `FileSystemAdapter` 检查路径。它通过 `ArchiveFactory` 取得写入器，待写入器成功收尾后才提交临时归档。
- `DirectoryScanner` 通过 `FileSystemAdapter` 先序遍历目录并识别条目类型，通过 `MetadataService` 采集元数据。
- `FilterEngine` 按 `FilterCriteria` 匹配条目并补齐祖先目录和链接目标。`FilterResult` 按扫描顺序保存入选条目的索引。

#### 3.1.3 验证与还原对象模型

`VerifyService` 与 `RestoreService` 分别调用 `ArchiveReader` 的整包扫描能力，彼此独立。验证服务根据归档信息和扫描统计生成 `VerifyReport`，无需保存条目列表。还原服务在预检时收集条目描述，整包校验通过并生成恢复计划后，才开始写入目标目录。

![图 3-3 归档验证与还原类图](diagrams/export/design-3-3.png)

- 还原预检通过扫描回调收集条目描述和序号。`RestorePlanner` 结合 `PathValidator` 检查路径冲突与引用依赖，生成 `RestorePlan`。
- 第二遍读取复用同一归档句柄。`MetadataService` 和 `SpecialFileHandler` 根据统一条目恢复元数据、链接与特殊文件，无需解析 BKM 记录。
- `RestoreGuard` 登记本次创建的对象。失败或取消时按逆序清理，无法删除的对象及原因记入 `RollbackReport`。

#### 3.1.4 流管线与压缩加密对象模型

归档读写器用装饰器模式组合字节流的处理步骤，用策略模式选择每一步采用的算法。各层装饰器通过 `IByteSink` 或 `IByteSource` 连接，压缩和加密可独立启用。BKM 读写器负责解析条目边界，在逻辑条目层计算 CRC-32 和全局 SHA-256。

![图 3-4 字节流与转换装饰器类图](diagrams/export/design-3-4.png)

- 两种转换均启用时，写入数据从 `CompressSink` 经 `EncryptSink` 到达 `FileByteSink`。读取数据从 `FileByteSource` 经 `DecryptSource`、`DecompressSource` 还原为逻辑条目流。
- 读写器拥有各自的装饰器链。每层仅引用相邻的字节流对象，读写器按依赖逆序释放资源。

![图 3-5 压缩与加密策略类图](diagrams/export/design-3-5.png)

- `CodecFactory` 根据 `CompressionAlgo` 创建 `CompressionCodec` 的具体实现。`RleCodec`、`HuffmanCodec` 和 `Lz77Codec` 均按块压缩与解压。
- `EncryptSink` 和 `DecryptSource` 通过 `Cipher` 接口使用 `CodecFactory` 创建的 `AesCbcCipher` 实例。归档格式层负责检查算法标识与参数。

#### 3.1.5 自动化备份对象模型

定时备份与实时备份共用 `BackupService` 和 `ExecutionLog`，各自管理触发条件。`BackupScheduler` 将到期判断与备份执行分配给不同线程，耗时备份期间仍可处理后续调度。`RealtimeBackupService` 按会话合并目录变化，静默窗口结束后再触发备份。

![图 3-6 定时调度与归档淘汰类图](diagrams/export/design-3-6.png)

- `BackupScheduler` 维护 `ScheduleConfig` 列表，通过 `ScheduleStore` 读取和原子保存 `schedules.ini`。会话密码只保存在进程内存中。
- 新归档提交成功后，`RetentionManager` 根据任务 ID 和执行记录核实归属，按 `RetentionPolicy` 选择待淘汰的归档，生成 `PruneReport` 并记录结果。

![图 3-7 实时备份与目录监测类图](diagrams/export/design-3-7.png)

- 每个 `RealtimeSession` 独立持有 `RealtimeConfig`、会话状态和 `WindowsDirectoryWatcher`。监测回调在锁内更新待处理标记和最后变化时间，工作线程在锁外执行备份。
- `CoreRuntime` 创建共享的 `ExecutionLog` 实例，由该实例通过文件系统适配模块持久化执行记录。

#### 3.1.6 接口适配与界面层对象模型

图形界面和命令行通过同一组 `bm_*` 函数访问核心库。接口适配层负责转换调用参数、结果与错误，`CoreRuntime` 管理进程内共享服务的生命周期。图形界面将后台执行和取消操作集中在 `CoreClient`，各页面负责收集输入和展示结果。

![图 3-8 核心库运行时与任务控制类图](diagrams/export/design-3-8.png)

- `CoreRuntime` 统一持有任务协调器、执行日志、备份服务、定时调度器和实时备份服务。各次请求独立持有文件句柄、进度和取消状态。

![图 3-9 图形界面与 CoreClient 类图](diagrams/export/design-3-9.png)

- `MainWindow` 组合备份、还原、验证、定时备份、实时备份五个页面与 `TaskProgressDialog`。主窗口和各页面均由 `QWidget` 派生。
- 各页面与进度对话框通过 `CoreClient` 发起操作。`CoreClient` 持有工作线程 `QThread` 与取消句柄，通过 `progressChanged` 和 `taskFinished` 信号向界面线程传递进度和结果。
- `BackupCli` 直接调用核心库 C 接口完成命令分派，无需依赖 Qt。

#### 3.1.7 文件系统适配与任务控制对象模型

文件系统适配模块封装 Windows 文件操作、元数据转换与目录监测，备份和还原服务决定处理顺序与失败处理方式。任务控制模块通过 `TaskCoordinator` 协调进程内的备份互斥。业务服务为每次请求绑定 `ProgressReporter` 和 `CancelToken`，用于报告进度和响应取消请求。共享对象与业务服务的关系见图 3-8。

![图 3-10 文件系统适配与元数据处理类图](diagrams/export/design-3-10.png)

- `DirectoryScanner` 与 `RestoreService` 分别通过 `MetadataService` 采集和恢复元数据。Windows 安全描述符的转换由 `MetadataService` 负责。
- `WindowsDirectoryWatcher` 通过回调上报目录变化，事件合并与备份触发由实时会话处理。
- 只有 `BackupService` 申请和释放备份任务槽。收到 `BM_ERR_BUSY` 时，定时任务跳过本次执行，实时会话保留变化并等待。
- 扫描器借用本次请求的进度报告器和取消标志。归档读写期间，业务服务统计已处理字节数，流管线检查取消标志。

### 3.2 核心类与接口契约

#### 3.2.1 运行时与任务控制

`bm_*` 导出函数共用无状态辅助函数转换选项、结果与异常。`CoreRuntime::instance()` 在进程内惰性创建唯一运行时。运行时先创建共享依赖，再构造引用它们的服务。

| 生命周期 | 对象与所有权 |
| --- | --- |
| 进程 | `CoreRuntime` 持有 `TaskCoordinator`、`ExecutionLog`、`ArchiveFactory`、`BackupService`、`RetentionManager`、`BackupScheduler` 和 `RealtimeBackupService`。调度器和实时服务引用同一备份服务 |
| 请求 | `bm_*_execute` 在调用线程绑定进度回调与取消句柄。验证和还原服务按请求创建，读写器及流缓冲区不在请求间共享 |
| 实时会话 | `RealtimeBackupService` 持有活动会话。每个会话独占配置、监测对象、工作线程和待处理状态，停止完成后释放 |

调用方卸载核心库前停止调度和全部实时会话，等待同步调用返回后再释放回调上下文。停止操作在工作线程外执行，不在回调中等待自身退出。运行时按构造的逆序释放服务和共享依赖。

`TaskCoordinator` 用互斥量保护任务槽，用条件变量通知等待者。等待不代表取得任务槽，只有 `BackupService` 成功申请后才负责释放。各入口的忙碌处理见 2.1.3。

| 操作 | 契约 |
| --- | --- |
| `tryStartBackup()` | 尝试占用备份任务槽；成功返回 `true`，已占用返回 `false` |
| `finishBackup()` | 释放任务槽并通知等待者 |
| `waitUntilAvailable(stopRequested)` | 在锁内检查空闲或停止条件，返回后由备份服务重新竞争任务槽 |
| `notifyStop()` | 与等待谓词共用同一互斥量进行同步，唤醒等待中的会话检查停止标志 |

| 对象 | 关键行为 |
| --- | --- |
| `Error` | 继承 `std::exception`，保存 `ErrorCode`、中文消息和出错对象上下文。导出函数通过 `translateException` 转换为 `bm_error`，映射规则见 2.6 |
| `CancelToken` | `request()` 和 `isCancelled()` 共享原子标志，均不阻塞、不抛异常。执行线程在条目与分块边界检查取消 |
| `ProgressReporter` | `setTotal(total)` 设置预计字节数。`report(phase, processed, total, currentPath)` 默认按 100 ms 间隔节流，首次上报、`reportPhase(phase)` 切换阶段及完成时立即通知 |

#### 3.2.2 备份、扫描与筛选

`BackupService::backup(options, progress, cancel)` 接收备份选项 `BackupOptions`，参数 `progress` 与 `cancel` 分别引用本次任务的进度报告器与取消标志。成功时返回包含归档路径和统计信息的 `BackupResult`。服务负责路径与覆盖策略校验、临时文件生命周期及最终提交。扫描器与筛选器只处理条目描述，普通文件内容在写入阶段读取。

| 操作 | 输入与结果 |
| --- | --- |
| `DirectoryScanner::scan(sourceRoot, cancel, progress)` | 返回先序排列的 `ScannedEntry` 列表，每项包含磁盘路径和统一条目描述。按文件标识识别硬链接，不跟随软链接或目录联接 |
| `FilterEngine::apply(entries, criteria)` | 生成入选集合与显式排除集合，补齐依赖后按扫描顺序返回 `FilterResult` 中的条目索引。结果为空报 `BM_ERR_FILTER_EMPTY` |
| `FilterEngine::matches(entry, criteria)` | 组合独立的无状态条件函数。`isExplicitlyExcluded(path, criteria)` 判定显式排除，优先于包含条件 |
| `FilterEngine::resolveDependencies(entries, selected, excluded)` | 补齐祖先目录和链接目标，引用目标被显式排除时报 `BM_ERR_CONFLICT` |

新增筛选条件只扩展匹配阶段。依赖补齐只读取条目和两个集合，具体规则见 2.5.5。备份服务通过 `ArchiveFactory` 取得写入器，提交与失败清理的顺序见 4.1.1。

#### 3.2.3 打包、解包与格式适配

`ArchiveFactory::createWriter(file, options)` 按输出格式构造并初始化写入器，默认使用 `BkmArchiveWriter`。`ArchiveFactory::createReader(file, password)` 从已打开文件的起点识别格式，BKM 归档使用 `BkmArchiveReader`。业务服务通过 `ArchiveWriter` 和 `ArchiveReader` 交换 `ArchiveEntry`，无需解析 BKM 字段。

`ArchiveEntry` 表示跨模块传递的相对路径、类型、数据长度、元数据和链接目标。`ArchiveHeader`、`EntryHeader` 和 `MetadataRecord` 属于 BKM 内部记录。`BkmFormat` 在两种表示之间转换，先检查长度与字段边界，再访问缓冲区。业务模块不接触二进制记录。

`BkmFormat` 的 `writeHeader`、`parseHeader` 和 `validateHeader` 处理版本与字段组合。`writeEntryHeader`、`parseEntryHeader`、`writeMetadata` 和 `parseMetadata` 负责条目与元数据转换。各字段的类型、偏移、校验范围和兼容规则以 2.4 为准。

**写入契约**

每次备份独占一个写入器。只有 `finish` 成功后，备份服务才能提交临时归档。

| 操作 | 行为 |
| --- | --- |
| `writeEntry(entry, dataSource, cancel)` | 写入条目头、元数据、扩展字段与数据，同时更新条目 CRC 与全局散列；数据读取或校验失败抛异常 |
| `finish(cancel)` | 依次输出压缩尾块、加密尾块，刷新文件端点，回填归档头并刷盘关闭。各层只收尾一次，任一层失败立即中止，不提交临时文件 |
| `abort()` | 幂等释放尚未关闭的管线和文件端点，不再输出尾块。保留首个错误，调用方清理临时文件 |

BKM 将数据 CRC 放在条目头内。普通文件用同一只读句柄先分块计算长度与 CRC，再回到文件开头，写出条目头并流式复制文件内容。两遍均检查取消，第二遍复核长度和 CRC。不能阻止并发写入、无法回到开头或两遍结果不一致时中止备份。链接目标等短数据直接在内存中计算 CRC。该方案增加一次源文件读取，无需缓存整个文件或回写已压缩的条目头。

**读取契约**

读取器借用调用方持有的文件句柄，独占本遍的解码器和缓冲区。逐条读取时，调用方须在末尾调用 `finish()`。整包扫描时由 `scan()` 完成收尾。

| 操作 | 行为 |
| --- | --- |
| `info()` | 返回格式、版本、算法和条目数等通用信息 |
| `scan(progress, cancel, onEntry)` | 从尚未读取条目的状态开始，分块消费所有条目并上报进度，检查取消请求。`finish()` 成功后返回实际条目数和逻辑字节数 |
| `nextEntry()` | 读完并校验上一条目，解析下一条目，返回 `ArchiveEntry`。链接目标随描述返回，普通文件内容由调用方分块读取。到达末尾返回空 |
| `readEntryData(buffer, capacity)` | 读取当前条目数据片段，更新条目 CRC 与全局散列，返回读取字节数 |
| `skipEntryData()` | 跳过当前条目剩余数据并更新校验状态 |
| `finish()` | 确认所有条目已消费、解密和解压正常结束且无尾随数据，校验条目数、逻辑长度和全局散列。失败时丢弃本遍状态并向上传递错误 |

`scan()` 复用 `nextEntry()` 和 `readEntryData()`。当前条目校验通过后，才向可选的 `onEntry` 回调传递条目描述和序号。回调收到的条目在整包校验通过前仅供暂存。读取、校验或回调失败时，或收到取消请求时，读取器立即终止本遍扫描，调用方丢弃暂存结果。错误上下文包含失败原因和可确定的条目位置。

#### 3.2.4 流式转换与校验

`IByteSink` 与 `IByteSource` 分别定义写入和读取操作。归档读写器组装装饰器链，组合顺序和所有权见 3.1.4。装饰器只处理字节流，格式实现负责条目边界及校验范围。

**压缩策略**

`CompressionCodec` 是分块压缩策略接口，`RleCodec`、`HuffmanCodec`、`Lz77Codec` 分别实现 2.5.1～2.5.3 的算法。每个实现只处理单个内存分块，分块之间不共享状态。写入时按选项选择算法，读取时按归档标识选择算法。

| 操作 | 行为 |
| --- | --- |
| `algo()` | 返回算法枚举（RLE、Huffman 或 LZ77） |
| `compressChunk(input, output)` | 压缩单个分块并返回 `CompressionResult`（是否采用压缩体与输出字节）；输出不小于输入时供上层选择原始存储 |
| `decompressChunk(input, expectedSize, output)` | 解码单个分块并校验输出长度恰为 `expectedSize`，编码非法、截断或长度不符时抛 `BM_ERR_INTEGRITY` |

**加密策略**

`CodecFactory::createCipher(algorithm, mode, password, parameters)` 创建一次转换独占的 `Cipher`。写入时由具体实现生成并返回公开参数，读取时由格式层提供已解析的参数。装饰器只调用 `update` 和 `final`，按实际输出长度传递数据，不假设输入输出等长。未加密时省略该装饰器。

`AesCbcCipher` 封装密钥派生和 OpenSSL EVP 上下文，独立处理 IV、盐值及填充。对象不可复制，析构时释放上下文并清零密钥与内部缓冲。

| 操作 | AES-256-CBC 实现行为 |
| --- | --- |
| `update(input, size, output)` | 流式处理输入数据并返回输出字节数 |
| `final(output)` | 写出 PKCS#7 填充尾块（加密）或校验并去除填充（解密）；填充非法映射为 `BM_ERR_PASSWORD` |

**完整性校验**

| 操作 | 行为 |
| --- | --- |
| `Sha256Hasher::update(data, size)` | 追加数据到散列上下文 |
| `Sha256Hasher::final()` | 完成计算并返回 32 字节散列值，重置上下文以支持重复使用 |
| `Sha256Hasher::equals(a, b)` | 恒定时间比较两个 32 字节散列 |
| `Crc32::compute(data, size, seed)` | 计算（或增量续算）数据的 CRC-32，初值 `0xFFFFFFFF`，最终按位取反 |

#### 3.2.5 验证、恢复计划与回滚

`VerifyService` 与 `RestoreService` 分别通过 `ArchiveFactory::createReader(file, password)` 创建读取器。两者独立管理文件句柄、进度与取消状态。

| 服务入口 | 行为 |
| --- | --- |
| `VerifyService::verify(options, progress, cancel)` | 只读打开归档，调用 `scan(progress, cancel, null)`，将扫描统计与 `info()` 返回的格式信息组合为 `VerifyReport`。失败或取消时传递 `Error`，不生成成功报告 |
| `RestoreService::restore(options, progress, cancel)` | 检查目标目录，协调预检与写入，成功返回含恢复数量和元数据警告的 `RestoreResult` |
| `RestoreService::preparePlan(file, password, progress, cancel)` | 调用 `scan(progress, cancel, onEntry)` 收集条目描述和序号。整包预检成功后才调用 `RestorePlanner::buildPlan(entries)` |
| `RestoreService::writeEntries(file, password, plan, destDir, progress, cancel)` | 重用同一文件句柄重建读取器，按归档顺序读取并核对计划。第二遍收尾成功后才创建链接 |

`RestorePlanner` 使用 `PathValidator` 检查路径和大小写冲突，通过 `validateDependencies` 与 `detectCycles` 检查引用。`orderEntries` 生成分阶段的 `RestorePlan`，普通文件保留原归档顺序，目录创建与目录元数据恢复采用相反的深度顺序，详见 2.5.6。

`RestoreGuard` 在首次创建目标对象前生效，失败或取消时由 `RestoreService` 显式回滚，将报告附加到原错误。析构仅在未提交且未显式回滚时执行兜底清理。

| 操作 | 行为 |
| --- | --- |
| `trackCreated(path, type)` | 在成功创建文件、目录或链接后登记，供回滚使用 |
| `commit()` | 标记还原成功，清空记录，析构时不执行清理 |
| `rollback()` | 逆序尝试删除每个登记对象，不抛异常，单项失败不打断后续清理。返回 `RollbackReport`，残留列表为空表示清理完成 |

#### 3.2.6 定时调度、实时会话与执行记录

**定时备份**

`BackupScheduler` 用一个调度线程计算触发时间，一个工作线程执行定时备份与淘汰。调度线程每次只向空闲的工作线程提交一个任务快照。工作线程处理该快照期间，其他到期任务记为跳过。只有 `BackupService` 可以占用进程内备份槽。

| `BackupScheduler` 操作 | 行为 |
| --- | --- |
| `start()` | 同一实例重复启动无副作用。等待调度线程确认取得调度器锁并加载配置后返回成功。锁被占用时返回 `BM_ERR_BUSY`，配置管理仍可用。启动失败时释放已取得的资源 |
| `stop()` | 停止分派，唤醒两个线程，等待已交接任务完成并由调度线程回收工作线程、释放调度器锁并退出，再清理会话密码 |
| `addSchedule(config, expectedRevision)` / `updateSchedule(config, expectedRevision)` / `removeSchedule(id, expectedRevision)` | 以调用方读取的配置版本为条件提交变更。新任务分配 UUID，更新保留原 ID。仅在保存成功后更新内存列表，删除任务时清除会话密码 |
| `listSchedules()` | 返回配置版本号与任务列表副本（含 `nextRunTime` 与最近执行状态） |
| `setSessionSecret(id, password)` | 仅在运行调度器的进程内设置或清除任务密码，密码对象支持安全清零 |

`schedulerLoop()` 按 `calculateNextRun(config, now)` 计算的时间等待。工作线程通过 `triggerTask(config)` 执行任务。`RetentionManager::prune(archiveDir, taskId, policy, protectedArchive)` 只在备份成功后调用，返回记录已删除文件和失败项的 `PruneReport`。触发、配置锁和淘汰规则见 2.5.7。

**实时备份**

`RealtimeBackupService` 管理实时会话。每个会话由监测线程接收变化，工作线程合并变化并调用备份服务。两个线程共享同一份待处理状态，备份执行期间监测继续运行。

| `RealtimeBackupService` 操作 | 行为 |
| --- | --- |
| `start(config, progress)` | 校验监视目录与归档目录，创建会话与监测线程，成功后返回会话标识；启动失败清理资源并抛异常 |
| `stop(sessionId)` | 请求停止（丢弃待处理事件）、停止监测线程并等待工作线程退出，失败时保持原状态并报告错误 |
| `workerLoop(session)` | 等待合并窗口满足后调用备份，处理忙碌或执行结果；备份期间新事件保留待处理标记 |
| `onChange(session)` | 在会话锁内记录最后变化时间，置位 `pendingChange`，唤醒工作线程 |

会话的启动、停止和等待顺序见 4.1.5。备份线程不得持有会话锁执行文件读写，停止请求必须能唤醒正在等待任务槽的会话。

**执行记录**

`ExecutionLog` 以线程安全的环形队列保存最近的 `ExecutionRecord`，并将结果追加到用户目录下的日志文件。`bm_execution_log_recent` 返回由核心库分配的记录列表。调用方按 2.2.3 的约定，对非空列表调用一次 `bm_free` 整体释放，无需单独释放记录或内部字符串。执行记录不包含密码或密钥。

#### 3.2.7 文件系统与平台能力

`FileSystemAdapter` 归文件系统适配模块，封装 Win32 路径转换和文件句柄操作。它不决定备份、恢复或调度策略，失败时携带路径与系统错误返回或抛出 `Error`。

| 操作 | 行为 |
| --- | --- |
| `enumerate(dir)` / `fileInfo(path)` | 枚举目录及读取类型、文件标识；不跟随链接 |
| `openRead(path)` / `createWrite(path)` | 返回 RAII 文件句柄。需两遍读取时只允许共享读，拒绝写入和删除共享，无法获取稳定的输入句柄时报告冲突 |
| `createDirectory(path)` / `remove(path)` | 创建目录及删除指定对象；链接按链接本身处理 |
| `commitArchive(temp, target, policy)` | 在同卷内按覆盖策略原子提交临时归档 |

`MetadataService` 引用 `FileSystemAdapter`，用 `readMetadata(path)` 采集属主、权限、属性和时间，用 `restoreMetadata(path, record, mode)` 返回恢复结果。`RestoreService` 决定目录元数据的恢复时机和失败策略。

`SpecialFileHandler` 通过 `isSupported(type)` 查询能力，通过 `restore(entry, destination, onCreated)` 按类型分派到符号链接、目录联接或硬链接创建函数。创建成功立即回调登记，供还原失败时回滚。无法恢复的类型返回 `BM_ERR_UNSUPPORTED`。

`WindowsDirectoryWatcher` 归文件系统适配模块，持有目录句柄、监测线程与变化回调。`start(dir, onChange)` 注册监测并启动线程；`watchLoop()` 使用 `ReadDirectoryChangesW` 接收变化；`stop()` 取消 I/O、等待线程退出并释放句柄。回调只上报变化，不直接执行备份；合并策略由实时会话决定。

#### 3.2.8 界面适配

`CoreClient` 持有工作线程、当前任务状态与取消句柄。同步调用返回后释放输入，实时会话的回调上下文按 2.2.3 保留至停止完成。发送结果前复制动态字段并释放原始结果。进度和结果通过 Qt 队列信号传递。

| 操作 | 行为 |
| --- | --- |
| `runBackup(options)` / `runRestore(options)` / `runVerify(options)` | 把选项填充为 C 结构体，创建取消句柄，在工作线程调用对应 `bm_*_execute`，结束后发出 `taskFinished` |
| `scheduleAdd(config)` / `scheduleList()` / `scheduleRemove(id)` / `scheduleSetSecret(id, password)` | 调用定时任务相关 C 接口，在界面线程同步返回结果（核心库内部已加锁） |
| `realtimeStart(config)` / `realtimeStop(id)` | 在工作线程调用实时备份 C 接口并返回会话标识或错误 |
| `cancelCurrent()` | 调用 `bm_cancel_request` 请求取消当前任务，不阻塞界面线程 |
| `onProgress(info)` | 进度回调静态入口，把 `bm_progress` 的副本打包为信号跨线程投递到界面线程 |

`BackupCli::main` 按 2.3.2 的命令约定分派操作。`readPasswordInteractive()` 和 `readPasswordStdin()` 分别处理无回显输入和标准输入，密码使用后清零。`mapExitCode(errorCode)` 将核心库错误码转换为进程退出码。

## 4. 动态建模

### 4.1 系统场景

#### 4.1.1 场景：创建备份（UC-01）

![图 4-1 创建备份顺序图](diagrams/export/design-4-1.png)

1. 手动请求经 `bm_backup_execute` 转换为 `BackupOptions`。定时与实时任务直接传入各自的配置。三个入口均为每次执行绑定独立的进度报告器和取消标志，再调用 `BackupService::backup`。
2. 服务申请任务槽，取得后校验源目录、目标位置、覆盖策略及处理选项。归档不得位于源目录树内。校验失败时不创建临时文件。
3. `DirectoryScanner` 扫描源目录，`FilterEngine` 筛选并补齐依赖。结果有效后，在目标目录创建临时文件。
4. `ArchiveFactory` 创建写入器。服务按顺序调用 `writeEntry`，普通文件按 3.2.3 的两遍读取规则处理。
5. `finish` 成功关闭临时文件后，`FileSystemAdapter::commitArchive` 在同卷内原子提交，再释放任务槽并返回统计结果。

提交前失败或取消时，先释放写入管线，再删除本次临时文件，最后释放已取得的任务槽。已有归档保持不变。

#### 4.1.2 场景：还原备份（UC-02）

![图 4-2 还原备份顺序图](diagrams/export/design-4-2.png)

1. `RestoreService` 校验目标目录不存在或为空且可写。以禁止写入和删除共享的方式打开归档，在两遍读取结束前保留同一文件句柄。
2. `preparePlan` 通过 `ArchiveFactory` 创建读取器，调用 `ArchiveReader::scan` 完成第一遍只读校验。回调按归档顺序收集条目描述和序号，不保留普通文件内容。校验失败或取消时丢弃列表，目标目录不变。
3. `RestorePlanner` 检查路径和引用并生成恢复计划。`RestoreService` 启用 `RestoreGuard` 后才开始创建目录。
4. 在同一句柄上回到归档起点，创建新的读取器。按原顺序核对序号、路径、类型和长度，分块恢复普通文件。第二遍 `finish` 成功后，按 2.5.6 的顺序创建链接和特殊文件。
5. 文件元数据随对应文件恢复，目录元数据最后由深至浅应用。默认模式将失败项列为警告，严格模式触发回滚，不恢复模式跳过元数据操作。
6. 全部完成后调用 `RestoreGuard::commit()`，返回统计和警告。写入期间失败或取消时调用 `rollback()`，逆序清理本次创建的内容。返回原始错误或取消结果，存在残留时一并展示回滚报告。

#### 4.1.3 场景：验证备份（UC-03）

![图 4-3 验证备份顺序图](diagrams/export/design-4-3.png)

1. `bm_verify_execute` 调用 `VerifyService::verify`。服务只读打开归档，通过 `ArchiveFactory` 创建读取器并取得归档信息。
2. 服务调用 `ArchiveReader::scan`，省略条目回调。读取器分块检查路径、数据长度与校验值，调用 `finish()` 确认转换正常结束、无尾随数据且整包校验通过。
3. 服务根据扫描统计与归档信息生成 `VerifyReport`，包括条目数、压缩算法和加密状态。失败时报告原因及可定位的出错条目，取消时返回取消结果。所有路径均释放读取器和文件句柄，归档保持不变。

#### 4.1.4 场景：设置与执行定时备份（UC-04、UC-05）

![图 4-4 设置与执行定时备份顺序图](diagrams/export/design-4-4.png)

1. `BackupScheduler::addSchedule` 校验源目录、归档目标、周期与首次执行时间、处理选项和保留策略。为新任务分配 UUID，`ScheduleStore` 校验版本并原子保存配置，版本冲突时提示刷新重试。
2. 同一用户仅启动一个调度器。加密任务在调度进程中通过 `bm_schedule_set_secret` 单独设置会话密码，重启后需重新提供。
3. 调度线程核对配置版本，确认任务仍启用且到期后更新下次触发时间，将配置快照交给空闲工作线程。工作线程检查密码并调用 `BackupService::backup`。工作线程忙或备份槽已占用时记录跳过。
4. 提交成功后记录归档身份，核对任务配置未变且提交记录保存成功后调用 `RetentionManager::prune`，仅淘汰归属明确的本任务归档。失败、取消、跳过或缺少密码时保留旧归档。结果写入 `ExecutionLog`，工作线程完成处理后清除忙碌标志。

#### 4.1.5 场景：开启、停止与自动实时备份（UC-06、UC-07）

![图 4-5 实时监测启停与自动备份顺序图](diagrams/export/design-4-5.png)

1. `bm_realtime_start` 调用 `RealtimeBackupService::start` 校验目录与选项。创建会话，启动 `WindowsDirectoryWatcher` 和工作线程，返回会话标识。
2. 监测回调通过 `onChange` 更新待处理标记和最后变化时间。静默窗口结束后，工作线程取走标记，检查停止请求，再调用备份服务。
3. 返回 `BM_ERR_BUSY` 时恢复待处理标记，等待槽位释放后重新检查静默窗口。成功时记录新全量归档，失败时报告错误并继续监测。执行期间的新变化留到下一轮。
4. `stop(sessionId)` 设置停止标志，丢弃未执行的变化并唤醒等待者。停止监测，等待已开始的备份和两个线程结束后移除会话。此后不再调用该会话的回调。

### 4.2 系统状态

#### 4.2.1 备份任务状态切换

一次备份任务（手动、定时或实时触发）在生命周期内处于以下状态之一：

| 状态 | 说明 |
| --- | --- |
| 空闲（Idle） | 尚无活动备份任务，任务槽可用 |
| 参数与环境校验（Validating） | 校验选项、源与目标路径、覆盖策略、筛选与密码，并尝试获取任务槽 |
| 扫描与筛选（Scanning） | 先序遍历源目录并完成筛选、依赖补齐 |
| 写入归档（Writing） | 创建临时归档并逐条目写入数据，经过压缩与加密管线 |
| 收尾提交（Finalizing） | 刷新管线尾块、回填归档头与头部 CRC、刷盘并按覆盖策略原子提交 |
| 成功（Succeeded） | 归档已提交，等待上报结果并释放任务槽 |
| 失败（Failed） | 任一阶段发生错误，等待清理临时文件并上报 |
| 已取消（Cancelled） | 用户请求取消，等待清理临时文件并上报 |

![图 4-6 备份任务状态转换图](diagrams/export/design-4-6.png)

- 正常路径：`Idle → Validating → Scanning → Writing → Finalizing → Succeeded → Idle`。`Validating` 成功条件为参数合法且 `tryStartBackup()` 返回成功；`Scanning → Writing` 条件为条目列表与筛选结果非空且临时归档已打开。
- 错误路径：校验失败、任务槽占用或归档冲突在 `Validating` 直接进入 `Failed`；读取或筛选错误在 `Scanning` 进入 `Failed`；读写失败、压缩/加密失败或空间不足在 `Writing` 进入 `Failed`；回填或重命名失败在 `Finalizing` 进入 `Failed`。
- 取消路径：校验、扫描、写入与收尾期间均检查取消标志。原子提交开始前响应取消并清理，提交成功后返回成功结果。
- 终止处理：`Failed` 与 `Cancelled` 均删除临时归档、不修改已有归档与源目录，随后释放任务槽回到 `Idle` 并上报错误码与消息；`Succeeded` 上报归档路径与统计信息后释放任务槽。
- 状态转换在单个执行线程内按顺序发生，获取成功后的任务槽持续占用至业务完成或清理结束；获取失败的请求不得释放其他任务的槽；实时与定时触发复用同一状态模型，仅在任务槽占用时的进入策略上不同（定时跳过、实时等待）。

#### 4.2.2 实时备份会话状态切换

每个实时备份会话在 `RealtimeBackupService` 中独立维护状态：

| 状态 | 说明 |
| --- | --- |
| 未启动（Stopped） | 会话尚未创建或已完全停止 |
| 启动中（Starting） | 校验配置、创建会话并启动目录监测线程 |
| 监测中（Monitoring） | 监测线程正常工作，等待文件变化事件 |
| 变化合并中（Debouncing） | 已收到变化事件，处于静默合并窗口内 |
| 等待任务槽（WaitingForSlot） | 合并窗口结束但备份任务槽被占用，保留待处理标记 |
| 备份中（BackingUp） | 已取得任务槽，正在执行全量备份 |
| 停止中（Stopping） | 已收到停止请求，正在丢弃待处理事件、停止监测线程并等待已开始的备份和线程退出 |

![图 4-7 实时备份会话状态转换图](diagrams/export/design-4-7.png)

- 启动：`Stopped → Starting → Monitoring`；校验失败或监测线程启动失败直接回到 `Stopped` 并返回错误。
- 变化处理：`Monitoring → Debouncing` 由文件变化事件触发；静默窗口内再次变化重置计时并保持 `Debouncing`；窗口结束后若存在待处理变化进入 `WaitingForSlot`。
- 任务槽竞争：`WaitingForSlot` 在任务槽被占用时保持原状态等待；取得任务槽后进入 `BackingUp`；等待期间收到停止请求进入 `Stopping` 并丢弃待处理事件。
- 备份完成：`BackingUp → Monitoring`（无新变化）或 `BackingUp → Debouncing`（备份期间产生新变化，重新合并）；备份失败同样记录日志并回到监测流程。
- 停止：监测、合并、等待和备份期间均可进入 `Stopping`。丢弃未执行的事件，等待已开始的备份和两个线程结束，移除会话后回到 `Stopped`。
