// Shows that webcam_interface.dll works, using only its C interface.
// The camera stays off unless --camera and its name are given.

#include "probe.hpp"

#include <cstdlib>
#include <iostream>

#ifndef _WIN32

int main(int argc, char** argv) {
    int result = EXIT_FAILURE;
    try {
        result = run_probe({argv + 1, argv + argc});
    } catch (const std::exception& exception) {
        std::cout << "Unexpected failure: " << exception.what() << "\nFAILED\n";
    }
    return result;
}

#else

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

std::string to_utf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    result.pop_back(); // The final 0
    return result;
}

} // namespace

// Camera names can hold any letter, so both the arguments and the output must be Unicode.
int wmain(int argc, wchar_t** argv) {
    const UINT old_code_page = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    int result = EXIT_FAILURE;
    try {
        std::vector<std::string> arguments;
        for (int i = 1; i < argc; ++i) {
            arguments.push_back(to_utf8(argv[i]));
        }
        result = run_probe(arguments);
    } catch (const std::exception& exception) {
        std::cout << "Unexpected failure: " << exception.what() << "\nFAILED\n";
    }
    std::cout.flush();
    if (old_code_page != 0) {
        SetConsoleOutputCP(old_code_page);
    }
    return result;
}

#endif
