#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace {

constexpr int ft_numeric_floating = 3;
constexpr int contst_readnewdir = 1;
constexpr ULONGLONG TICKS_PER_SECOND = 10000000ULL;
constexpr ULONGLONG TICKS_PER_DAY = 24ULL * 60ULL * 60ULL * TICKS_PER_SECOND;

using ContentGetSupportedFieldProc = int(__stdcall*)(int, char*, char*, int);
using ContentGetValueWProc = int(__stdcall*)(wchar_t*, int, int, void*, int, int);
using ContentSendStateInformationWProc = void(__stdcall*)(int, wchar_t*);

ULONGLONG filetime_to_ull(const FILETIME& filetime) {
    ULARGE_INTEGER value{};
    value.LowPart = filetime.dwLowDateTime;
    value.HighPart = filetime.dwHighDateTime;
    return value.QuadPart;
}

FILETIME ull_to_filetime(ULONGLONG ticks) {
    ULARGE_INTEGER value{};
    value.QuadPart = ticks;

    FILETIME filetime{};
    filetime.dwLowDateTime = value.LowPart;
    filetime.dwHighDateTime = value.HighPart;
    return filetime;
}

int fail(const char* message) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    return 1;
}

bool replace_filename(wchar_t* path, const wchar_t* filename) {
    wchar_t* slash = std::wcsrchr(path, L'\\');
    if (!slash) {
        return false;
    }

    *(slash + 1) = L'\0';
    return wcscat_s(path, MAX_PATH, filename) == 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        return fail("usage: smoke.exe <path-to-fileage.wdx>");
    }

    HMODULE plugin = LoadLibraryW(argv[1]);
    if (!plugin) {
        return fail("LoadLibraryW failed");
    }

    auto get_supported_field = reinterpret_cast<ContentGetSupportedFieldProc>(
        GetProcAddress(plugin, "ContentGetSupportedField")
    );
    auto get_value_w = reinterpret_cast<ContentGetValueWProc>(
        GetProcAddress(plugin, "ContentGetValueW")
    );
    auto send_state_w = reinterpret_cast<ContentSendStateInformationWProc>(
        GetProcAddress(plugin, "ContentSendStateInformationW")
    );

    if (!get_supported_field || !get_value_w || !send_state_w) {
        FreeLibrary(plugin);
        return fail("required exports are missing");
    }

    char field_name[64]{};
    char units[256]{};
    const int field_type = get_supported_field(0, field_name, units, static_cast<int>(sizeof(field_name)));
    if (field_type != ft_numeric_floating || std::strcmp(field_name, "Age") != 0) {
        FreeLibrary(plugin);
        return fail("field metadata is wrong");
    }

    if (std::strcmp(units, "seconds|minutes|hours|days|weeks|months|years") != 0) {
        FreeLibrary(plugin);
        return fail("unit metadata is wrong");
    }

    wchar_t temp_path[MAX_PATH]{};
    wchar_t temp_file[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, temp_path) || !GetTempFileNameW(temp_path, L"age", 0, temp_file)) {
        FreeLibrary(plugin);
        return fail("could not create temp path");
    }

    HANDLE file = CreateFileW(
        temp_file,
        GENERIC_WRITE | FILE_WRITE_ATTRIBUTES,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(temp_file);
        FreeLibrary(plugin);
        return fail("could not create temp file");
    }

    const char contents[] = "age smoke test";
    DWORD written = 0;
    WriteFile(file, contents, static_cast<DWORD>(sizeof(contents) - 1), &written, nullptr);

    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    FILETIME two_days_old = ull_to_filetime(filetime_to_ull(now) - (2ULL * TICKS_PER_DAY));
    if (!SetFileTime(file, nullptr, nullptr, &two_days_old)) {
        CloseHandle(file);
        DeleteFileW(temp_file);
        FreeLibrary(plugin);
        return fail("could not set temp file time");
    }
    CloseHandle(file);

    unsigned char value_buffer[512]{};
    double* age_days = reinterpret_cast<double*>(value_buffer);
    const int value_type = get_value_w(temp_file, 0, 3, value_buffer, sizeof(value_buffer), 0);

    DeleteFileW(temp_file);

    if (value_type != ft_numeric_floating) {
        FreeLibrary(plugin);
        return fail("ContentGetValueW returned the wrong type");
    }

    if (std::fabs(*age_days - 2.0) > 0.01) {
        std::fprintf(stderr, "FAIL: expected about 2 days, got %.6f\n", *age_days);
        FreeLibrary(plugin);
        return 1;
    }

    const wchar_t* display = reinterpret_cast<const wchar_t*>(value_buffer + sizeof(double));
    if (std::wcsstr(display, L" d") == nullptr) {
        FreeLibrary(plugin);
        return fail("display string is missing the unit suffix");
    }
    if (std::wcschr(display, L'.') != nullptr) {
        FreeLibrary(plugin);
        return fail("display string should not contain decimals");
    }

    wchar_t minute_temp_file[MAX_PATH]{};
    if (!GetTempFileNameW(temp_path, L"age", 0, minute_temp_file)) {
        FreeLibrary(plugin);
        return fail("could not create minute temp file");
    }

    file = CreateFileW(
        minute_temp_file,
        GENERIC_WRITE | FILE_WRITE_ATTRIBUTES,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(minute_temp_file);
        FreeLibrary(plugin);
        return fail("could not create minute temp file handle");
    }

    WriteFile(file, contents, static_cast<DWORD>(sizeof(contents) - 1), &written, nullptr);
    GetSystemTimeAsFileTime(&now);
    FILETIME five_minutes_old = ull_to_filetime(filetime_to_ull(now) - (322ULL * TICKS_PER_SECOND));
    if (!SetFileTime(file, nullptr, nullptr, &five_minutes_old)) {
        CloseHandle(file);
        DeleteFileW(minute_temp_file);
        FreeLibrary(plugin);
        return fail("could not set minute temp file time");
    }
    CloseHandle(file);

    unsigned char minute_value_buffer[512]{};
    const int minute_value_type = get_value_w(minute_temp_file, 0, 0, minute_value_buffer, sizeof(minute_value_buffer), 0);
    DeleteFileW(minute_temp_file);

    if (minute_value_type != ft_numeric_floating) {
        FreeLibrary(plugin);
        return fail("minute age returned the wrong type");
    }

    const double minute_numeric_seconds = *reinterpret_cast<double*>(minute_value_buffer);
    const wchar_t* minute_display = reinterpret_cast<const wchar_t*>(minute_value_buffer + sizeof(double));
    if (std::fabs(minute_numeric_seconds - 322.0) > 2.0 || std::wcsstr(minute_display, L" min") == nullptr) {
        std::fprintf(stderr, "FAIL: expected about 322 seconds displayed as minutes, got %.6f / %S\n", minute_numeric_seconds, minute_display);
        FreeLibrary(plugin);
        return 1;
    }
    if (std::wcscmp(minute_display, L"5 min") != 0) {
        std::fprintf(stderr, "FAIL: expected 322 seconds to display as 5 min, got %S\n", minute_display);
        FreeLibrary(plugin);
        return 1;
    }

    wchar_t zip_virtual_path[MAX_PATH]{};
    wcsncpy_s(zip_virtual_path, argv[1], _TRUNCATE);
    if (!replace_filename(zip_virtual_path, L"FileAgeWdx-x86.zip\\FileAge.wdx")) {
        FreeLibrary(plugin);
        return fail("could not build zip virtual path");
    }

    unsigned char zip_value_buffer[512]{};
    const int zip_value_type = get_value_w(zip_virtual_path, 0, 3, zip_value_buffer, sizeof(zip_value_buffer), 0);
    if (zip_value_type != ft_numeric_floating) {
        FreeLibrary(plugin);
        return fail("zip virtual path did not return an age");
    }

    wchar_t zip_current_path[MAX_PATH]{};
    wcsncpy_s(zip_current_path, argv[1], _TRUNCATE);
    if (!replace_filename(zip_current_path, L"FileAgeWdx-x86.zip\\")) {
        FreeLibrary(plugin);
        return fail("could not build zip current path");
    }

    wchar_t archive_entry[] = L"pluginst.inf";
    send_state_w(contst_readnewdir, zip_current_path);
    const int relative_zip_value_type = get_value_w(
        archive_entry,
        0,
        3,
        zip_value_buffer,
        sizeof(zip_value_buffer),
        0
    );
    if (relative_zip_value_type != ft_numeric_floating) {
        FreeLibrary(plugin);
        return fail("relative zip entry did not return an age");
    }

    FreeLibrary(plugin);

    std::printf("OK: FileAge.wdx loaded, returned %S, and resolved ZIP entries\n", display);
    return 0;
}
