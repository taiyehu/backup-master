# C++ 实现规范

- 按 [系统设计](../docs/design.md) 第 1.1、2.2、2.7 节组织代码。使用 C++17、UTF-8 无 BOM、4 空格缩进。类名用 `PascalCase`，函数和成员用 `lowerCamelCase`，枚举值用 `UPPER_SNAKE_CASE`，文件名用 `snake_case`。
- 核心库不依赖 Qt。GUI 和 CLI 通过公开 C 接口调用业务能力。修改 `src/api/` 或调用边界时同时遵循 [公开接口规范](../include/AGENTS.md)。
- 复用既定模块和扩展点，保持依赖方向。备份、还原、验证服务彼此独立，整包扫描共用 `ArchiveReader`。
- 用 RAII 管理文件句柄、临时文件、线程和 OpenSSL 上下文。检查失败与取消路径，保留原始错误，按设计清理或回滚。密码和密钥用毕清零，禁止写入日志、错误信息或持久化文件。
