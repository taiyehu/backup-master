#include <backup/core.h>
#include <iostream>
#include <string>
#include <algorithm>
#include "password.h"
#include <map>
#include <memory>
#include <filesystem>
#include <atomic>
#include <thread>
#include <ctime>
#include <vector>
#include <charconv>

namespace {
std::atomic<bool> stopping{};
BOOL WINAPI stopRun(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    stopping = true;
    return TRUE;
}

int status(int code, const bm_error& error) {
    if (code) std::cerr << error.message << '\n';
    return !code ? 0 : code == BM_ERR_INVALID_ARG ? 2 : 1;
}

int listLog(const char* id = nullptr) {
    bm_execution_list* records{};
    bm_error error{};
    int code = bm_schedule_history(id, 50, &records, &error);
    if (code) return status(code, error);
    for (uint64_t i = 0; i < records->count; ++i) {
        auto& r = records->items[i];
        if (r.started) std::cout << (r.immediate ? "立即 " : "自动 ") << r.started << " -> ";
        else std::cout << "记录 ";
        std::cout << r.time << " " << r.task_id << " " << r.message << " " << r.archive << '\n';
    }
    bm_free(records);
    return 0;
}

uint64_t numeric(const std::string& value, uint64_t maximum = UINT32_MAX) {
    uint64_t n{};
    auto end = value.data() + value.size();
    auto result = std::from_chars(value.data(), end, n);
    if (result.ec != std::errc{} || result.ptr != end || n > maximum) throw std::invalid_argument("number");
    return n;
}

int foreground(bool realtime, bm_schedule_config& c, const Password& password, const std::string& id) {
    bm_error error{};
    uint64_t session{};
    if (!SetConsoleCtrlHandler(stopRun, TRUE)) return 1;
    int code = realtime ? bm_realtime_start(&c, password.get(), nullptr, nullptr, &session, &error)
                        : bm_scheduler_start(&error);
    if (!code) {
        if (!realtime && password.get()) code = bm_schedule_set_secret(id.c_str(), password.get(), &error);
        if (!code) {
            std::cout << "已启动，按 Ctrl+C 停止。\n" << std::flush;
            std::string previous;
            while (!stopping) {
                bm_execution_list* logs{};
                if (bm_execution_log_recent(1, &logs, nullptr) == BM_OK) {
                    if (logs->count) {
                        auto& record = logs->items[0];
                        auto text = std::to_string(record.time) + " " + record.message + " " + record.archive;
                        if (text != previous) std::cout << text << std::endl;
                        previous = text;
                    }
                    bm_free(logs);
                }
                Sleep(200);
            }
        }
        auto out = code ? nullptr : &error;
        int stopped = realtime ? bm_realtime_stop(session, out) : bm_scheduler_stop(out);
        if (!code) code = stopped;
    }
    SetConsoleCtrlHandler(stopRun, FALSE);
    return status(code, error);
}

int automatic(int argc, wchar_t** argv) {
    if (argc < 3) throw std::invalid_argument("command");
    bool realtime = std::wstring(argv[1]) == L"realtime";
    std::wstring action(argv[2]);
    auto listTasks = realtime ? bm_realtime_task_list : bm_schedule_list;
    if (action == L"log" && argc == 3) return listLog();
    std::map<std::string, std::string> args;
    std::vector<std::pair<std::string, std::string>> fields;
    bool encrypted = false, stdinSecret = false, disabled = false, unencrypted = false;
    for (int i = 3; i < argc; ++i) {
        auto key = std::filesystem::path(argv[i]).u8string();
        if (key == "--unencrypted") { unencrypted = true; continue; }
        if (key == "--encrypted") { encrypted = true; continue; }
        if (key == "--disabled") { disabled = true; continue; }
        if (key == "--password-stdin") { stdinSecret = true; continue; }
        if (++i >= argc || key.rfind("--", 0)) throw std::invalid_argument("option");
        auto value = std::filesystem::path(argv[i]).u8string();
        if (value.empty() || value.rfind("--", 0) == 0) throw std::invalid_argument("value");
        if (key == "--include-path" || key == "--exclude-path" || key == "--type" ||
            key == "--name" || key == "--exclude-name" ||
            key == "--owner" || key == "--after" || key == "--before" || key == "--min-size" || key == "--max-size") {
            fields.emplace_back(key.substr(2), value);
        } else {
            static const std::vector<std::string> allowed{"--task-name","--source","--watch","--archive-dir",
                "--prefix","--interval","--first","--max-count","--max-age-days","--compress","--overwrite","--id","--revision"};
            if (std::find(allowed.begin(), allowed.end(), key) == allowed.end() ||
                !args.emplace(key, value).second) throw std::invalid_argument("argument");
        }
    }
    bm_error error{};
    if (action == L"list" && argc == 3) {
        bm_schedule_list_result* list{};
        auto code = listTasks(&list, &error);
        if (code) return status(code, error);
        std::cout << "配置版本 " << list->revision << '\n';
        if (!list->host_running) std::cout << "没有后台进程，请打开图形界面或运行 schedule run。\n";
        for (uint64_t i = 0; i < list->count; ++i) {
            auto& item = list->items[i];
            std::cout << item.task_id << " " << item.name << " "
                      << (item.running ? "备份中" : item.credential_error ? "未启动（请补录密码）" :
                          item.enabled ? "已启动" : "未启动")
                      << (item.encrypted ? " 加密" : "")
                      << (item.single_file ? " 文件 " : " 目录 ") << item.source_root << " -> " << item.archive_dir
                      << (realtime ? " 最小间隔 " : " 周期 ") << item.interval_seconds << " 秒";
            if (!realtime) std::cout << " 下次 " << item.next_run;
            std::cout << " " << item.last_status << '\n';
        }
        bm_free(list);
        return 0;
    }
    bool temporary = realtime && action == L"run" && args.count("--watch");
    if (realtime && (args.count("--first") || (action == L"run" && !temporary && argc != 3)))
        throw std::invalid_argument("realtime");
    if (args.count("--watch") && !temporary) throw std::invalid_argument("watch");
    if (!temporary && args.count("--prefix")) {
        std::cerr << "任务归档使用任务名称，请使用 --task-name。\n";
        return 2;
    }
    if (unencrypted && (encrypted || stdinSecret || action != L"update")) throw std::invalid_argument("encryption");
    if (stdinSecret && action != L"run" && action != L"add" && action != L"update")
        throw std::invalid_argument("password");
    auto id = args["--id"];
    if (!id.empty() && action != L"run" && action != L"add") {
        bm_schedule_list_result* snapshot{};
        auto code = listTasks(&snapshot, &error);
        if (code) return status(code, error);
        bool found = false;
        for (uint64_t i = 0; i < snapshot->count; ++i)
            if (id == snapshot->items[i].task_id) found = true;
        bm_free(snapshot);
        if (!found) {
            std::cerr << "此类型中没有该任务。\n";
            return 1;
        }
    }
    if (!id.empty() && action == L"log") return listLog(id.c_str());
    if (!id.empty() && action == L"execute") {
        stopping = false;
        if (!SetConsoleCtrlHandler(stopRun, TRUE)) return 1;
        std::atomic<bool> done{};
        std::thread monitor([&] {
            while (!done) {
                if (stopping) bm_schedule_cancel(id.c_str(), nullptr);
                Sleep(50);
            }
        });
        int code = bm_schedule_execute(id.c_str(), &error);
        done = true;
        monitor.join();
        SetConsoleCtrlHandler(stopRun, FALSE);
        if (!code) std::cout << "备份成功\n";
        return status(code, error);
    }
    bm_schedule_config c{};
    c.struct_size = sizeof(c);
    c.task_id = id.c_str();
    c.enabled = !disabled;
    c.encrypted = encrypted || stdinSecret;
    c.source_root = args[temporary ? "--watch" : "--source"].c_str();
    c.archive_dir = args["--archive-dir"].c_str();
    c.name = args["--task-name"].c_str();
    c.prefix = args.count("--prefix") ? args["--prefix"].c_str() : "backup";
    if (realtime) {
        c.interval_seconds = 60;
        c.max_count = 10;
    }
    if (args.count("--interval")) c.interval_seconds = uint32_t(numeric(args["--interval"]));
    if (args.count("--first")) c.first_run = numeric(args["--first"], 253402300799LL);
    else if (action == L"add") c.first_run = std::time(nullptr) + c.interval_seconds;
    if (args.count("--max-count")) c.max_count = uint32_t(numeric(args["--max-count"]));
    if (args.count("--max-age-days")) c.max_age_days = uint32_t(numeric(args["--max-age-days"]));
    const std::map<std::string, int> algos{{"",0},{"none",0},{"rle",1},{"huffman",2},{"lz77",3}};
    const std::map<std::string, int> policies{{"",0},{"unique",0},{"replace",1},{"fail",2}};
    c.compression = algos.at(args["--compress"]);
    c.overwrite = policies.at(args["--overwrite"]);
    std::vector<bm_filter> filters;
    for (auto& f : fields) filters.push_back({f.first.c_str(), f.second.c_str()});
    c.filters = filters.data();
    c.filter_count = uint32_t(filters.size());
    if (action == L"run") {
        Password password;
        if (stdinSecret) password.readPasswordStdin();
        return foreground(temporary, c, password, id);
    }
    Password saved;
    if (stdinSecret) {
        saved.readPasswordStdin();
        c.password = saved.get();
    }
    if (action == L"add" && encrypted && !stdinSecret) throw std::invalid_argument("password");
    uint64_t revision{};
    if (args.count("--revision")) revision = numeric(args.at("--revision"), UINT64_MAX);
    if (!args.count("--revision") || action == L"update") {
        bm_schedule_list_result* list{};
        auto code = listTasks(&list, &error);
        if (code) return status(code, error);
        if (!args.count("--revision")) revision = list->revision;
        if (action == L"update") {
            for (uint64_t i = 0; i < list->count; ++i) {
                auto& old = list->items[i];
                if (id != old.task_id) continue;
                if (!unencrypted && !c.encrypted) c.encrypted = old.encrypted;
                if (!disabled) c.enabled = old.enabled;
                if (!args.count("--first")) c.first_run = old.first_run;
                break;
            }
        }
        bm_free(list);
    }
    int code;
    if ((action == L"start" || action == L"stop") && !id.empty()) {
        code = bm_schedule_set_enabled(id.c_str(), action == L"start", revision, &error);
        if (!code) ++revision;
    } else if (action == L"add") {
        char created[37]{};
        code = (realtime ? bm_realtime_task_create : bm_schedule_create)(&c, revision, created, &revision, &error);
        if (!code) std::cout << created << '\n';
    } else if (action == L"update" && !id.empty()) {
        code = (realtime ? bm_realtime_task_update : bm_schedule_update)(&c, revision, &revision, &error);
    } else if (action == L"remove" && !id.empty()) {
        code = bm_schedule_remove(id.c_str(), revision, &revision, &error);
    } else throw std::invalid_argument("action");
    if (!code && action != L"stop" && action != L"remove" && !disabled) {
        bm_schedule_list_result* current{};
        if (!bm_schedule_list(&current, nullptr)) {
            if (!current->host_running) std::cout << "计划已保存，需打开图形界面或运行 schedule run 才能自动执行。\n";
            bm_free(current);
        }
    }
    if (!code) std::cout << "保存成功，配置版本 " << revision << '\n';
    return status(code, error);
}
} // namespace

int runAutomation(int argc, wchar_t** argv) {
    try { return automatic(argc, argv); }
    catch (...) {
        std::cerr << "自动化命令参数无效，请查看 backup-master help。\n";
        return 2;
    }
}
