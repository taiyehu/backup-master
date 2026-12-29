# BackupMaster

BackupMaster 是面向 Windows 10/11 x64 的文件备份与还原课程项目。核心库使用 C++17，通过 C 接口服务于命令行和 Qt Widgets 图形界面。

最低工具链为 Visual Studio 2019 16.11（v142）和 Windows SDK 10.0.19041.0，也可使用 VS 2022（v143）。构建需要 CMake 3.24 或更高版本、Qt 6.5 及以上的兼容 MSVC x64 套件和 vcpkg。

项目已完成需求与设计，旧实现保留在 Git 历史中。详见[需求分析](docs/requirements.md)、[系统设计](docs/design.md)和[文档构建说明](docs/README.md)。

当前版本通过图形界面和命令行提供备份、还原、验证、定时备份及实时监测。命令行运行 `backup-master help` 查看全部参数。

## 构建与运行

将 VCPKG_ROOT 指向已初始化的 vcpkg，CMAKE_PREFIX_PATH 指向 Qt MSVC x64 套件根目录。VS 2019 基线使用 Qt 6.5.3 MSVC 2019 x64。通过 vcpkg 清单安装 OpenSSL 和 GoogleTest。

在仓库根目录使用 PowerShell 运行以下命令。默认同时检查 Debug 和 Release。

    ./scripts/check.ps1
    ./build/v142/windows-msvc-debug/Debug/backup-master.exe --help
    ./build/v142/windows-msvc-debug/Debug/backup-master-gui.exe

单独检查环境可运行 ./scripts/preflight.ps1。使用 VS 2022 及配套 Qt 时运行 ./scripts/check.ps1 -Toolset v143。仅构建和测试一个配置时可指定 -Preset windows-msvc-debug 或 -Preset windows-msvc2022-release 等预设。构建产物位于 build 目录下对应工具集和预设的配置子目录中。

若 Windows 不允许当前账户创建符号链接，相关测试会单独标记跳过。请在有相应权限的环境复验。

## Release 部署

完成 Release 构建后运行 `./scripts/test-package.ps1`。脚本创建独立的 build/package-* 目录，使用 windeployqt 部署运行库和插件，限制子进程的 PATH 后检查 GUI 启动、版本号及 32 MiB 文件往返。成功后输出 BackupMaster.zip 的路径。目标机需安装 Microsoft Visual C++ 2015–2022 x64 运行库。解压后保留 DLL 和插件目录，双击 backup-master-gui.exe 启动。

在解压目录打开 PowerShell。假设 D:\Data 已存在，D:\Archives 已创建且位于源目录外，D:\Restored 不存在或为空。

    ./backup-master.exe backup --source D:\Data --archive D:\Archives\data.bkm --compress lz77 --overwrite fail
    ./backup-master.exe verify --archive D:\Archives\data.bkm
    ./backup-master.exe restore --archive D:\Archives\data.bkm --dest D:\Restored

加密时三条命令都加 `--password-stdin`，从标准输入提供密码。默认同名归档会另取唯一名称，请以程序输出的实际路径为准。定时配置保存在当前用户的 LocalAppData 下，需在 GUI 启动调度或保持 `schedule run` 进程运行。会话密码重启后重新输入。实时监测随会话结束而停止。

独立验证默认开启。配置 CMake 时传入 `-DBM_ENABLE_VERIFY=OFF` 可以移除验证入口，仍保留还原前的完整性检查。
