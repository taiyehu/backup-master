# BackupMaster

BackupMaster 是面向 Windows 10/11 x64 的文件备份与还原工具，可将单个文件或整个目录保存为 `.bkm` 归档。图形界面和命令行共用 C++17 核心库。

[从源码构建](#构建) · [启动程序](#运行) · [命令行示例](#命令行) · [自动化测试](#自动化测试) · [生成发布包](#打包发布) · [查阅文档](#文档导航)

## 功能特性

- **备份与还原**　保留目录结构、链接关系和文件元数据。还原前自动校验整个归档，也可单独验证归档。
- **筛选与存储**　按路径、名称、类型、时间、大小和所有者筛选，支持 RLE、Huffman、LZ77 压缩及 AES-256-CBC 加密。
- **自动备份**　按周期执行备份，按数量或时间保留历史归档，也可监测目录变化并自动备份。

## 构建

已有 `BackupMaster.zip` 可直接跳到[运行](#运行)。以下工程命令均在仓库根目录的 PowerShell 中执行。

### 环境要求

| 组件 | 要求 |
|---|---|
| Visual Studio 或 Build Tools | 2019 16.11（v142）或 2022（v143），安装 C++ 桌面开发工具 |
| Windows SDK | 10.0.19041.0 或更高版本，含 x64 库 |
| Qt | 6.5 或更高版本，与工具链兼容的 MSVC x64 套件，含 Widgets 和 windeployqt |
| CMake 和 Git | CMake 3.24 或更高版本，`cmake`、`ctest` 和 `git` 可从命令行调用 |
| vcpkg | 已完成初始化，根目录下有 `vcpkg.exe` |

### 环境配置

以下以 VS 2019 和 Qt 6.5.3 为例。将路径改为本机安装目录，在同一个 PowerShell 窗口继续执行后续命令。

```powershell
$env:VCPKG_ROOT = 'C:\vcpkg'
$env:CMAKE_PREFIX_PATH = 'C:\Qt\6.5.3\msvc2019_64'
```

### 编译构建

只想运行程序时，构建 Release 即可。

```powershell
.\scripts\build.ps1 -Preset windows-msvc-release
```

如果 PowerShell 提示“此系统上禁止运行脚本”，确认仓库来源可信后，可仅为本次进程指定执行策略：

```powershell
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File .\scripts\build.ps1 -Preset windows-msvc-release
```

[构建脚本](scripts/build.ps1) 自动检查环境、配置 CMake 并编译程序和测试目标。首次配置时，vcpkg 会根据 [依赖清单](vcpkg.json) 安装 OpenSSL 和 GoogleTest，可能需要联网。

| 目的 | PowerShell 命令 |
|---|---|
| 仅检查环境（默认 VS 2019） | `.\scripts\preflight.ps1` |
| 仅检查 VS 2022 环境 | `.\scripts\preflight.ps1 -Toolset v143` |
| 构建 VS 2019 的 Debug 和 Release | `.\scripts\build.ps1` |
| 仅构建 VS 2019 的 Debug | `.\scripts\build.ps1 -Preset windows-msvc-debug` |
| 构建 VS 2022 的 Debug 和 Release | `.\scripts\build.ps1 -Toolset v143` |
| 仅构建 VS 2022 的 Release | `.\scripts\build.ps1 -Preset windows-msvc2022-release` |

完整预设见 [CMakePresets.json](CMakePresets.json)。独立验证功能默认开启。如需裁剪此功能，配置 CMake 时传入 `-DBM_ENABLE_VERIFY=OFF`。还原前的完整性检查始终保留。

### 构建产物

| 工具链 | 配置 | 程序目录 |
|---|---|---|
| VS 2019 | Release | `build/v142/windows-msvc-release/Release/` |
| VS 2019 | Debug | `build/v142/windows-msvc-debug/Debug/` |
| VS 2022 | Release | `build/v143/windows-msvc2022-release/Release/` |
| VS 2022 | Debug | `build/v143/windows-msvc2022-debug/Debug/` |

## 运行

使用发布包时，先完整解压，再进入含有 `backup_core.dll` 的目录。目标机需安装 Microsoft Visual C++ 2015–2022 x64 运行库。

从源码构建后，进入上表对应的程序目录。例如在仓库根目录执行：

```powershell
Set-Location .\build\v142\windows-msvc-release\Release
```

### 图形界面

双击 `backup-master-gui.exe`，或在程序目录执行：

```powershell
.\backup-master-gui.exe
```

### 命令行

在程序目录打开 PowerShell，查看帮助和版本。

```powershell
.\backup-master.exe help
.\backup-master.exe version
```

#### 创建、验证和还原备份

以下示例将 `D:\Data` 备份到 `D:\Archives`，再还原为 `D:\Restored\Data`。请先按实际情况替换路径。源目录和归档目录应已存在，归档目录须位于源目录之外。还原位置可包含其他文件。若已存在同名文件或目录，还原会停止，不合并、不覆盖。

**格式限制**　当前程序仅读写 BKM v3。v1、v2 归档请使用原版本还原，再重新备份。

加密归档需要密码。未提供密码时请使用 `--password-stdin` 或填写界面密码框。密码错误时请重新输入。若提示数据损坏或认证失败，请核对文件来源并尝试其他副本。

```powershell
# 使用 LZ77 压缩，遇到同名归档时停止
.\backup-master.exe backup --source 'D:\Data' --archive 'D:\Archives\data.bkm' --compress lz77 --overwrite fail

# 只读验证归档
.\backup-master.exe verify --archive 'D:\Archives\data.bkm'

# 还原到指定位置，保留 Data 目录本身
.\backup-master.exe restore --archive 'D:\Archives\data.bkm' --dest 'D:\Restored'
```

单文件备份可直接指定文件路径，例如 `.\backup-master.exe backup --source 'D:\Data\notes.txt' --archive 'D:\Archives\notes.bkm'`。还原到 `D:\Restored` 时会生成 `D:\Restored\notes.txt`。定时和实时任务均支持单文件，只有目录支持筛选。

### Windows 文件与筛选

手动、定时和实时备份共用筛选条件。勾选“启用筛选”，打开“设置筛选条件…”，点击“添加规则”。定时和实时任务的入口在高级设置中。点击行末减号删除规则，空白规则不生效。

- **路径**相对源目录，支持两种斜杠，不支持通配符。
- **名称**匹配各级文件和目录，忽略大小写。`*` 匹配零个或多个字符，`?` 匹配单个字符，例如 `报告?.pdf`。
- **包含**同类规则满足任意一条即可。若同时指定包含路径和包含名称，必须同时满足两类条件。
- **排除**始终优先，命中目录时跳过整棵子树。例如添加两条排除名称规则 `*.tmp` 和 `.git`，即可跳过临时文件和 Git 元数据目录。命令行对应 `--exclude-name "*.tmp" --exclude-name ".git"`。

GUI 使用本地时间，大小可选 B 到 TiB。CLI 使用 UTC 和字节。以下命令只备份文档目录内的普通文件，跳过缓存。

```powershell
.\backup-master.exe backup --source 'D:\Data' --archive 'D:\Archives\docs.bkm' --include-path '文档' --exclude-path '文档\缓存' --type file
```

- `--type` 可选 file、dir、symlink、hardlink、junction，分别表示普通文件、目录、符号链接、硬链接和目录联接。file 也匹配有硬链接的文件。仅选一个名称可独立还原，选中多个名称则保留链接关系。链接本身不会触发目录遍历。
- 属主可填 Windows 账户名、SID 或 `@current`。旧任务含不支持的类型时会停止，编辑任务并重新设置筛选条件后再启动。
- 完整功能以 NTFS 为准。其他文件系统依卷能力处理。创建符号链接需要相应权限。卷挂载点、未知重解析点和 EFS 加密对象会阻止备份，请按需明确排除。
- BKM v3 只保存默认数据流。命名流（含 Zone.Identifier）会丢失，稀疏文件与 NTFS 压缩文件仅保留逻辑内容。请查看备份警告或任务历史。

每一步成功后再执行下一步。如需加密，在以上三条命令末尾分别加上 `--password-stdin`，按提示输入同一密码。

#### 管理定时备份

```powershell
# 创建一个每小时执行一次的任务，周期单位为秒
.\backup-master.exe schedule add --task-name '每小时备份' --source 'D:\Data' --archive-dir 'D:\Archives' --interval 3600

# 查看已配置的任务和最近的执行记录
.\backup-master.exe schedule list
# 将 UUID 替换为列表中的任务编号
.\backup-master.exe schedule stop --id UUID
.\backup-master.exe schedule execute --id UUID
.\backup-master.exe schedule start --id UUID
.\backup-master.exe schedule log --id UUID

# 在前台启动调度器，按 Ctrl+C 停止
.\backup-master.exe schedule run
```

同一用户下任务名称唯一，不区分大小写，须是 1～100 个字符的合法 Windows 文件名。定时归档使用任务名称，例如 `每小时备份-20261230-143157.bkm`，默认重名追加序号。改名保留历史归档。旧任务重名或名称非法时自动分配“迁移任务-序号”。

图形界面分别选择日期和时间，执行间隔可组合周、天、小时、分钟、秒，并预览未来两次执行时间。命令行的 `--interval` 仍以秒为单位。新建默认启动，到下一计划点才执行。只保存可用 `--disabled`。立即备份不改变启动状态或原周期。用 `schedule update` 更新时提供完整的源、目标、名称、周期和处理选项，省略加密选项会保持原加密状态。加密任务使用 `--password-stdin` 设置密码，由当前 Windows 用户的 DPAPI 保护。显式传入 `--unencrypted` 可关闭加密。旧任务首次需补录密码，旧归档仍需原密码。

保存配置后，调度器运行期间才会按时执行任务。图形界面启动时会自动接管定时和实时任务，点击关闭或按 Alt+F4 时，空闲且没有已启动的自动任务会直接退出。有任务时可选择后台运行、退出或返回。手动操作或自动备份执行中，可等本次完成或取消后退出。托盘菜单中的“退出”可彻底关闭本程序。若图形界面正在运行，无需再运行 `schedule run`。调度期间可在另一个终端查询列表和日志。

#### 实时备份

在实时备份页创建文件或目录任务。首次启动建立全量备份，之后静默 5 秒或连续变化 5 分钟触发，最小间隔默认 60 秒。默认保留最近 10 份，删除任务保留已有归档。程序退出期间不监测，重新运行时按文件元数据检查离线变化，大小和时间等信息均未变化的修改可能漏检。两类任务不能重名。打开 GUI 或运行 `schedule run`、`realtime run` 中的任一命令即可承载两类任务。托盘菜单可以分别查看定时和实时任务。

```powershell
.\backup-master.exe realtime add --task-name '笔记' --source 'D:\Data\notes.txt' --archive-dir 'D:\Archives'
.\backup-master.exe realtime list
.\backup-master.exe realtime execute --id UUID
.\backup-master.exe realtime log --id UUID
.\backup-master.exe realtime stop --id UUID
.\backup-master.exe realtime start --id UUID
# 未打开 GUI 时运行，Ctrl+C 结束本进程
.\backup-master.exe realtime run
# 也可仅临时监测目录，不保存任务
.\backup-master.exe realtime run --watch 'D:\Data' --archive-dir 'D:\Archives'
```

使用 `realtime update` 时提供完整任务参数。`--interval` 设置最小间隔秒数，`--max-count` 和 `--max-age-days` 分别限制份数和天数，0 表示该项不限。使用 `realtime remove --id UUID` 删除任务。

## 自动化测试

解压发布包后，可从仓库根目录运行以下两项独立检查。将 `-ProgramDir` 改为包含 `backup-master.exe` 的目录。

[发布包文件检查](scripts/check-package-files.ps1)只读检查 8 个关键文件，包括两个程序入口、核心库、OpenSSL、Qt 和 Windows 平台插件。脚本一次列出缺失或大小为零的文件，不启动程序，也不验证文件内容或版本。

```powershell
.\scripts\check-package-files.ps1 -ProgramDir ..\BackupMaster
```

[备份自检](scripts/smoke-backup.ps1)需要启用独立验证功能的版本。

```powershell
.\scripts\smoke-backup.ps1 -ProgramDir ..\BackupMaster
```

脚本在独立临时目录中生成二进制文件和空目录，执行 LZ77 备份、验证与还原，检查文件的 SHA-256 和空目录是否保留。自检跳过元数据恢复，结束后清理测试目录。看到 `[OK]` 表示检查通过。

回到仓库根目录，运行[完整检查](scripts/check.ps1)：

```powershell
.\scripts\check.ps1
```

默认构建 VS 2019 的 Debug 和 Release，分别运行 CTest，最后检查工作区和暂存区的 Git 差异。可使用与 `build.ps1` 相同的 `-Preset` 或 `-Toolset` 参数。

已有构建产物时，可单独重跑对应配置的测试：

```powershell
ctest --preset windows-msvc-release
```

若当前账户没有创建符号链接的权限，相关测试可能跳过。请查看 CTest 的跳过记录。测试数据和执行结果见[软件测试报告](docs/testing.md)。

## 打包发布

要将程序分发给其他人，可生成便携式发布包 `BackupMaster.zip`。先完成 [Release 构建](#编译构建)，再在已配置 Qt 路径的 PowerShell 中回到仓库根目录，根据工具链选择一条命令。

```powershell
# VS 2019
.\scripts\package.ps1

# VS 2022
.\scripts\package.ps1 -Source .\build\v143\windows-msvc2022-release\Release
```

[打包脚本](scripts/package.ps1) 将 GUI、CLI、核心库、OpenSSL 和 Qt 依赖复制到独立目录，检查 GUI 启动和 CLI 版本，再用 32 MiB 文件完成备份、验证、还原及 SHA-256 比对。

检查通过后，脚本会打印 `build/package-<UUID>/BackupMaster.zip` 的实际路径。只需分发这个 ZIP 文件。接收方按[运行](#运行)中的说明安装 Visual C++ 运行库并完整解压，即可使用，无需安装 Qt 或编译工具。

## 项目结构

```text
BackupMaster/
├── include/backup/   核心库公开 C 接口
├── src/
│   ├── api/          C 接口适配层
│   ├── core/         归档、编解码、文件系统、任务控制与备份业务
│   ├── gui/          Qt Widgets 图形界面
│   └── cli/          命令行
├── tests/            单元测试、集成测试与性能分析
├── scripts/          环境检查、构建、测试与打包脚本
├── docs/             技术文档、UML 图表和实验报告
└── third/            第三方工具
```

## 文档导航

| 文档 | 文件路径 | 内容 |
|---|---|---|
| 需求分析说明书 | [`docs/requirements.md`](docs/requirements.md) | 功能需求、用例和质量要求 |
| 系统设计 | [`docs/design.md`](docs/design.md) | 架构、[图形界面](docs/design.md#231-图形界面设计)、[命令行](docs/design.md#232-命令行界面设计)、接口契约与归档格式 |
| 软件测试报告 | [`docs/testing.md`](docs/testing.md) | 测试用例、实际结果和性能分析 |
| 核心库公开接口 | [`include/backup/core.h`](include/backup/core.h) | C API、参数和资源所有权 |
| 文档构建说明 | [`docs/README.md`](docs/README.md) | 导出 UML 图表，生成 Word 和 PDF 实验报告 |
| 课程任务要求 | [`TODO.md`](TODO.md) | 实验目标与交付要求 |
| 开发任务记录 | [`TASKS.md`](TASKS.md) | 里程碑、任务依赖和验证记录 |
