#include <backup/core.h>
#include <windows.h>
#include <vector>
#include "password.h"
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <string>

int runAutomation(int argc, wchar_t** argv);

namespace {
std::mutex tokenMutex;
bm_cancel_t active{};

BOOL WINAPI interrupt(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    std::lock_guard<std::mutex> guard(tokenMutex);
    bm_cancel_request(active);
    return TRUE;
}

class ConsoleCancel {
public:
    ConsoleCancel() {
        active = bm_cancel_create();
        SetConsoleCtrlHandler(interrupt, TRUE);
    }
    ~ConsoleCancel() {
        SetConsoleCtrlHandler(interrupt, FALSE);
        std::lock_guard<std::mutex> guard(tokenMutex);
        bm_cancel_destroy(active);
        active = nullptr;
    }
};

void progress(const bm_progress* info, void*) {
    const char* stages[] = {"校验", "扫描", "写入", "还原", "验证", "清理"};
    std::cerr << stages[info->phase] << " ";
    if (info->total_bytes) {
        std::cerr << int(100.0 * info->processed_bytes / info->total_bytes) << "% ";
    }
    std::cerr << info->current_path << "\n";
}

int usage() {
    std::cerr << "参数错误，请运行 backup-master help 查看用法。\n";
    return 2;
}

class BackupCli {
public:
    static int mapExitCode(int code) {
        return code == BM_OK ? 0 : code == BM_ERR_INVALID_ARG ? 2 : 1;
    }

    static int main(int argc, wchar_t** argv) {
        if (argc < 2) return usage();
        std::wstring command(argv[1]);
        if (command == L"schedule" || command == L"realtime") return runAutomation(argc, argv);
        if (argc == 2 && (command == L"help" || command == L"--help")) {
            std::cout << "归档格式仅支持 BKM v3。\n用法：backup-master help | version\n"
                      << "backup-master backup --source <文件或目录> --archive <文件> [--overwrite unique|replace|fail]\n"
#ifndef BM_DISABLE_VERIFY
                      << "backup-master verify --archive <文件> [--password-stdin]\n"
#endif
                      << "backup-master restore --archive <文件> --dest <还原位置>（按原名还原，不覆盖同名对象）\n"
                      << "备份可选 --compress none|rle|huffman|lz77，目录备份另可使用筛选参数\n"
                      << "--include-path --exclude-path --name --exclude-name --type " << bm_supported_file_types() << "\n"
                      << "--after --before (UTC YYYY-MM-DD 或 YYYY-MM-DDThh:mm:ss) --min-size --max-size (字节) --owner 账户名|SID|@current\n"
                      << "还原可选 --metadata none|best-effort|strict。加密或解密请用 --password-stdin。\n"
                      << "schedule add|update --task-name 名称 --source 文件或目录 --archive-dir 目录 --interval 秒 [--disabled] [--password-stdin]\n"
                      << "  [--first Unix秒] [--max-count 份数] [--max-age-days 天数]\n"
                      << "  [--disabled] [--encrypted] [--revision 版本] 支持备份的筛选、覆盖和压缩选项\n"
                      << "schedule update 可用 --unencrypted 关闭加密，省略时保留加密状态。\n"
                      << "schedule list | log [--id UUID] | start|stop|execute|remove --id UUID | run\n"
                      << "更新时提供 --id UUID 和完整任务参数。实时任务使用 realtime add --task-name 名称 --source 文件或目录 --archive-dir 目录 [--interval 最小秒数] [--max-count 份数]\n"
                      << "realtime list|start|stop|update|execute|log|remove 与 schedule 参数相同，realtime run 承载所有自动任务。临时监测使用 realtime run --watch 目录 --archive-dir 目录 [--prefix 前缀]\n"
                      << "默认生成唯一文件名，按 Ctrl+C 取消。\n";
            return 0;
        }
        if (argc == 2 && (command == L"version" || command == L"--version")) {
            std::cout << bm_version() << '\n';
            return 0;
        }
        bool backup = command == L"backup";
        bool verify = false;
#ifndef BM_DISABLE_VERIFY
        verify = command == L"verify";
#endif
        if (!backup && !verify && command != L"restore") return usage();
        std::map<std::wstring, std::string> args;
        std::vector<std::pair<std::string, std::string>> fields;
        bool encrypted = false;
        for (int i = 2; i < argc; ++i) {
            std::wstring key(argv[i]);
            if (key == L"--password-stdin" && !encrypted) {
                encrypted = true;
                continue;
            }
            if (++i == argc || key.rfind(L"--", 0)) return usage();
            auto value = std::filesystem::path(argv[i]).u8string();
            if (value.empty() || value.rfind("--", 0) == 0) return usage();
            if (key == L"--archive" || (backup ? key == L"--source" || key == L"--overwrite" ||
                key == L"--compress" : !verify && (key == L"--dest" || key == L"--metadata"))) {
                if (!args.emplace(key, value).second) return usage();
            } else if (backup) fields.emplace_back(std::filesystem::path(key.substr(2)).u8string(), value);
            else return usage();
        }
        if (!args.count(L"--archive") || (!verify && !args.count(backup ? L"--source" : L"--dest"))) return usage();
        Password password;
        if (encrypted) {
            try { password.readPasswordStdin(); }
            catch (...) {
                std::cerr << "请从标准输入提供非空密码。\n";
                return 2;
            }
        }
        auto archive = args[L"--archive"].c_str();
        bm_error error{};
        ConsoleCancel cancel;
        if (!active) {
            std::cerr << "无法创建取消句柄，请重试。\n";
            return 1;
        }
        int code;
#ifndef BM_DISABLE_VERIFY
        if (verify) {
            bm_verify_options options{sizeof(options), archive, password.get()};
            bm_verify_result result{sizeof(result)};
            code = bm_verify_execute(&options, &result, progress, nullptr, active, &error);
            if (!code) {
                const char* algorithms[] = {"无", "RLE", "Huffman", "LZ77"};
                std::cout << "验证成功，归档有效，共 " << result.entry_count << " 项，压缩算法 "
                          << algorithms[result.compression] << (result.encrypted ? "，已加密" : "，未加密") << '\n';
            }
        } else
#endif
        if (backup) {
            int policy = BM_OVERWRITE_UNIQUE;
            if (args.count(L"--overwrite")) {
                auto value = args[L"--overwrite"];
                if (value == "replace") policy = BM_OVERWRITE_REPLACE;
                else if (value == "fail") policy = BM_OVERWRITE_FAIL;
                else if (value != "unique") return usage();
            }
            bm_backup_options options{sizeof(options), args[L"--source"].c_str(), archive, policy};
            std::map<std::string, int> algorithms{{"", BM_NONE}, {"none", BM_NONE}, {"rle", BM_RLE},
                                                  {"huffman", BM_HUFFMAN}, {"lz77", BM_LZ77}};
            if (!algorithms.count(args[L"--compress"])) return usage();
            std::vector<bm_filter> filters;
            for (auto& field : fields) filters.push_back({field.first.c_str(), field.second.c_str()});
            options.filters = filters.data();
            options.filter_count = uint32_t(filters.size());
            options.compression = algorithms.at(args[L"--compress"]);
            options.password = password.get();
            bm_backup_result result{};
            result.struct_size = sizeof(result);
            code = bm_backup_execute(&options, &result, progress, nullptr, active, &error);
            if (!code) std::cout << "备份成功，共 " << result.entry_count << " 项，保存到 " << result.archive_path << '\n';
            if (result.warnings) std::cerr << "备份警告：" << result.warnings;
            bm_free(result.warnings);
            bm_free(result.archive_path);
        } else {
            bm_restore_options options{sizeof(options), archive, args[L"--dest"].c_str()};
            std::map<std::string, int> modes{{"", BM_METADATA_DEFAULT}, {"none", BM_METADATA_NONE},
                {"strict", BM_METADATA_STRICT}, {"best-effort", BM_METADATA_DEFAULT}};
            if (!modes.count(args[L"--metadata"])) return usage();
            options.metadata_mode = modes.at(args[L"--metadata"]);
            options.password = password.get();
            bm_restore_result result{};
            result.struct_size = sizeof(result);
            code = bm_restore_execute(&options, &result, progress, nullptr, active, &error);
            if (!code) std::cout << "还原成功，共 " << result.file_count << " 个文件，"
                                << result.directory_count << " 个目录。\n" << result.actual_path << '\n';
            bm_free(result.actual_path);
            if (result.warnings) {
                for (uint64_t i = 0; i < result.warnings->count; ++i) {
                    auto& item = result.warnings->items[i];
                    std::cerr << "还原警告 " << item.path << "：" << item.reason << '\n';
                }
                bm_free(result.warnings);
            }
            if (result.rollback) {
                for (uint64_t i = 0; i < result.rollback->count; ++i) {
                    auto& item = result.rollback->items[i];
                    std::cerr << "残留 " << item.path << "：" << item.reason << '\n';
                }
                bm_free(result.rollback);
            }
        }
        if (code) {
            std::cerr << error.message << '\n';
            if (code == BM_ERR_PASSWORD_REQUIRED || code == BM_ERR_PASSWORD) {
                std::cerr << "请使用 --password-stdin 从标准输入提供密码。\n";
            } else if (code == BM_ERR_IO || code == BM_ERR_NOT_FOUND) {
                std::cerr << "请检查路径、文件状态与访问权限。\n";
            }
        } else {
            std::cerr << "完成 100%\n";
        }
        return mapExitCode(code);
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        return BackupCli::main(argc, argv);
    } catch (...) {
        std::cerr << "无法处理命令，请检查输入路径。\n";
        return 1;
    }
}
