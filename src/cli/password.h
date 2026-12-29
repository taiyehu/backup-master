#pragma once

#include <windows.h>
#include <array>
#include <iostream>
#include <stdexcept>

class Password {
public:
    Password() = default;
    Password(const Password&) = delete;
    Password& operator=(const Password&) = delete;
    ~Password() { SecureZeroMemory(bytes.data(), bytes.size()); }

    const char* get() const { return bytes[0] ? bytes.data() : nullptr; }

    void readPasswordStdin() {
        auto input = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode{};
        if (GetConsoleMode(input, &mode)) {
            readPasswordInteractive(input, mode);
        } else {
            size_t i = 0;
            for (;;) {
                DWORD count{};
                char c{};
                if (!ReadFile(input, &c, 1, &count, nullptr)) {
                    if (GetLastError() == ERROR_BROKEN_PIPE) break;
                    throw std::runtime_error("stdin");
                }
                if (!count || c == '\n') break;
                if (!c || i + 1 == bytes.size()) throw std::runtime_error("stdin");
                if (c != '\r') bytes[i++] = c;
            }
        }
        if (!get()) throw std::runtime_error("stdin");
    }

private:
    void readPasswordInteractive(HANDLE input, DWORD mode) {
        std::cerr << "请输入密码：" << std::flush;
        if (!SetConsoleMode(input, mode & ~ENABLE_ECHO_INPUT)) throw std::runtime_error("console");
        wchar_t wide[4096]{};
        DWORD count{};
        BOOL ok = ReadConsoleW(input, wide, DWORD(std::size(wide) - 1), &count, nullptr);
        SetConsoleMode(input, mode);
        std::cerr << '\n';
        if (count && wide[count - 1] != L'\n') ok = FALSE;
        while (count && (wide[count - 1] == L'\r' || wide[count - 1] == L'\n')) --count;
        int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, int(count), bytes.data(),
                                    int(bytes.size() - 1), nullptr, nullptr);
        SecureZeroMemory(wide, sizeof(wide));
        if (!ok || !n) throw std::runtime_error("console");
    }
    std::array<char, 16384> bytes{};
};
