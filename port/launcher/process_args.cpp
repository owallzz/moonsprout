#include "process_args.hpp"

#include <cstddef>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#elif defined(__APPLE__)
#include <crt_externs.h>
#elif defined(__linux__)
#include <fstream>
#include <iterator>
#endif

namespace mppm::launcher::process_args {

std::vector<std::string> original() {
    std::vector<std::string> args;
#if defined(_WIN32)
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; i++) {
            const int len = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string arg(len > 0 ? len - 1 : 0, '\0');
            if (len > 1) {
                WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, arg.data(), len, nullptr, nullptr);
            }
            args.push_back(std::move(arg));
        }
        LocalFree(argv);
    }
#elif defined(__APPLE__)
    const int argc = *_NSGetArgc();
    char** argv = *_NSGetArgv();
    for (int i = 1; i < argc; i++) {
        args.emplace_back(argv[i] != nullptr ? argv[i] : "");
    }
#elif defined(__linux__) && !defined(__ANDROID__)
    // NUL-separated, with a trailing NUL after the last argument.
    std::ifstream file("/proc/self/cmdline", std::ios::binary);
    const std::string all{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    std::size_t start = 0;
    bool first = true;
    while (start < all.size()) {
        std::size_t end = all.find('\0', start);
        if (end == std::string::npos) {
            end = all.size();
        }
        if (!first) {
            args.push_back(all.substr(start, end - start));
        }
        first = false;
        start = end + 1;
    }
#endif
    return args;
}

#if defined(_WIN32)

namespace {

// Quotes one argument the way CommandLineToArgvW reads it back.
std::wstring quote_argument(const std::string& utf8) {
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring arg(len > 0 ? len - 1 : 0, L'\0');
    if (len > 1) {
        MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, arg.data(), len);
    }
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out = L"\"";
    for (std::size_t i = 0;; i++) {
        std::size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            i++;
            backslashes++;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
        } else {
            out.append(backslashes, L'\\');
        }
        out.push_back(arg[i]);
    }
    out.push_back(L'"');
    return out;
}

} // namespace

std::wstring command_line(const std::wstring& program, const std::vector<std::string>& arguments) {
    std::wstring line = L"\"" + program + L"\"";
    for (const std::string& arg : arguments) {
        line += L" " + quote_argument(arg);
    }
    return line;
}

#endif

} // namespace mppm::launcher::process_args
