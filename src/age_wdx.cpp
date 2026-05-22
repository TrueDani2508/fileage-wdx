#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <cmath>
#include <new>
#include <string>
#include <vector>

namespace {

constexpr int ft_nomorefields = 0;
constexpr int ft_numeric_floating = 3;
constexpr int ft_nosuchfield = -1;
constexpr int ft_fileerror = -2;

constexpr int contst_readnewdir = 1;
constexpr int FIELD_AGE = 0;

constexpr char UNITS_A[] = "seconds|minutes|hours|days|weeks|months|years";

constexpr double SECONDS_PER_MINUTE = 60.0;
constexpr double SECONDS_PER_HOUR = 60.0 * SECONDS_PER_MINUTE;
constexpr double SECONDS_PER_DAY = 24.0 * SECONDS_PER_HOUR;
constexpr double SECONDS_PER_WEEK = 7.0 * SECONDS_PER_DAY;
constexpr double SECONDS_PER_MONTH = 30.436875 * SECONDS_PER_DAY;
constexpr double SECONDS_PER_YEAR = 365.2425 * SECONDS_PER_DAY;

struct ZipEntry {
    std::wstring name;
    FILETIME last_write_time_utc;
};

SRWLOCK g_current_path_lock = SRWLOCK_INIT;
std::wstring g_current_path;

SRWLOCK g_zip_cache_lock = SRWLOCK_INIT;
std::wstring g_zip_cache_path;
FILETIME g_zip_cache_last_write{};
ULONGLONG g_zip_cache_size = 0;
std::vector<ZipEntry> g_zip_cache_entries;

void copy_string(char* destination, int maxlen, const char* source) {
    if (destination == nullptr || maxlen <= 0) {
        return;
    }

    const size_t count = static_cast<size_t>(maxlen);
    strncpy_s(destination, count, source, _TRUNCATE);
}

bool equals_ignore_case(wchar_t left, wchar_t right) {
    return std::towlower(left) == std::towlower(right);
}

bool ends_with_separator(const std::wstring& value) {
    if (value.empty()) {
        return false;
    }

    const wchar_t last = value.back();
    return last == L'\\' || last == L'/';
}

bool is_separator(wchar_t value) {
    return value == L'\\' || value == L'/';
}

bool is_absolute_path(const std::wstring& path) {
    if (path.size() >= 2 && path[1] == L':') {
        return true;
    }

    return path.size() >= 2 && is_separator(path[0]) && is_separator(path[1]);
}

std::wstring get_current_path() {
    AcquireSRWLockShared(&g_current_path_lock);
    std::wstring result = g_current_path;
    ReleaseSRWLockShared(&g_current_path_lock);
    return result;
}

void set_current_path(const wchar_t* path) {
    if (path == nullptr) {
        return;
    }

    AcquireSRWLockExclusive(&g_current_path_lock);
    g_current_path = path;
    ReleaseSRWLockExclusive(&g_current_path_lock);
}

std::wstring combine_current_path(const std::wstring& filename) {
    if (filename.empty() || is_absolute_path(filename)) {
        return filename;
    }

    std::wstring current = get_current_path();
    if (current.empty()) {
        return filename;
    }

    if (!ends_with_separator(current)) {
        current += L'\\';
    }

    return current + filename;
}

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

uint16_t read_u16(const unsigned char* data) {
    return static_cast<uint16_t>(data[0]) |
           (static_cast<uint16_t>(data[1]) << 8);
}

uint32_t read_u32(const unsigned char* data) {
    return static_cast<uint32_t>(data[0]) |
           (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) |
           (static_cast<uint32_t>(data[3]) << 24);
}

bool wildcard_extension_matches_at(const std::wstring& path, size_t offset, const wchar_t* extension) {
    for (size_t index = 0; extension[index] != L'\0'; ++index) {
        if (offset + index >= path.size() || !equals_ignore_case(path[offset + index], extension[index])) {
            return false;
        }
    }

    return true;
}

bool split_zip_virtual_path(const std::wstring& virtual_path, std::wstring& zip_path, std::wstring& entry_path) {
    constexpr const wchar_t* EXTENSIONS[] = {
        L".zip",
        L".zipx",
        L".jar",
        L".war",
        L".ear",
        L".apk",
        L".docx",
        L".xlsx",
        L".pptx",
        L".odt",
        L".ods",
        L".odp",
        L".epub"
    };

    for (size_t offset = 0; offset < virtual_path.size(); ++offset) {
        if (virtual_path[offset] != L'.') {
            continue;
        }

        for (const wchar_t* extension : EXTENSIONS) {
            if (!wildcard_extension_matches_at(virtual_path, offset, extension)) {
                continue;
            }

            const size_t extension_length = std::wcslen(extension);
            const size_t separator_index = offset + extension_length;
            if (separator_index >= virtual_path.size() || !is_separator(virtual_path[separator_index])) {
                continue;
            }

            zip_path = virtual_path.substr(0, separator_index);
            entry_path = virtual_path.substr(separator_index + 1);
            return !zip_path.empty() && !entry_path.empty();
        }
    }

    return false;
}

std::wstring normalize_entry_name(const std::wstring& name) {
    std::wstring normalized;
    normalized.reserve(name.size());

    size_t start = 0;
    while (start < name.size() && is_separator(name[start])) {
        ++start;
    }

    for (size_t index = start; index < name.size(); ++index) {
        wchar_t value = name[index];
        if (value == L'\\') {
            value = L'/';
        }
        normalized += static_cast<wchar_t>(std::towlower(value));
    }

    while (!normalized.empty() && normalized.back() == L'/') {
        normalized.pop_back();
    }

    return normalized;
}

std::wstring multibyte_to_wide(const char* data, int byte_count, UINT code_page) {
    if (data == nullptr || byte_count <= 0) {
        return {};
    }

    int length = MultiByteToWideChar(code_page, 0, data, byte_count, nullptr, 0);
    if (length <= 0 && code_page != CP_ACP) {
        length = MultiByteToWideChar(CP_ACP, 0, data, byte_count, nullptr, 0);
        code_page = CP_ACP;
    }

    if (length <= 0) {
        return {};
    }

    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(code_page, 0, data, byte_count, &result[0], length);
    return result;
}

bool dos_datetime_to_filetime(uint16_t dos_date, uint16_t dos_time, FILETIME& result) {
    if (dos_date == 0) {
        return false;
    }

    SYSTEMTIME local_system_time{};
    local_system_time.wYear = static_cast<WORD>(((dos_date >> 9) & 0x7F) + 1980);
    local_system_time.wMonth = static_cast<WORD>((dos_date >> 5) & 0x0F);
    local_system_time.wDay = static_cast<WORD>(dos_date & 0x1F);
    local_system_time.wHour = static_cast<WORD>((dos_time >> 11) & 0x1F);
    local_system_time.wMinute = static_cast<WORD>((dos_time >> 5) & 0x3F);
    local_system_time.wSecond = static_cast<WORD>((dos_time & 0x1F) * 2);

    FILETIME local_file_time{};
    if (!SystemTimeToFileTime(&local_system_time, &local_file_time)) {
        return false;
    }

    return LocalFileTimeToFileTime(&local_file_time, &result) != FALSE;
}

bool unix_time_to_filetime(uint32_t unix_time, FILETIME& result) {
    constexpr ULONGLONG EPOCH_DIFFERENCE_SECONDS = 11644473600ULL;
    result = ull_to_filetime((static_cast<ULONGLONG>(unix_time) + EPOCH_DIFFERENCE_SECONDS) * 10000000ULL);
    return true;
}

bool extra_field_modified_time(const unsigned char* data, size_t size, FILETIME& result) {
    size_t offset = 0;
    while (offset + 4 <= size) {
        const uint16_t tag = read_u16(data + offset);
        const uint16_t field_size = read_u16(data + offset + 2);
        offset += 4;

        if (offset + field_size > size) {
            return false;
        }

        if (tag == 0x5455 && field_size >= 5) {
            const uint8_t flags = data[offset];
            if ((flags & 0x01) != 0) {
                return unix_time_to_filetime(read_u32(data + offset + 1), result);
            }
        }

        offset += field_size;
    }

    return false;
}

bool get_file_identity(const std::wstring& path, FILETIME& last_write_time, ULONGLONG& size) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)) {
        return false;
    }

    ULARGE_INTEGER file_size{};
    file_size.LowPart = attributes.nFileSizeLow;
    file_size.HighPart = attributes.nFileSizeHigh;

    last_write_time = attributes.ftLastWriteTime;
    size = file_size.QuadPart;
    return true;
}

bool read_file_slice(HANDLE file, ULONGLONG offset, DWORD size, std::vector<unsigned char>& buffer) {
    buffer.assign(size, 0);

    LARGE_INTEGER distance{};
    distance.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, distance, nullptr, FILE_BEGIN)) {
        return false;
    }

    DWORD bytes_read = 0;
    if (!ReadFile(file, buffer.data(), size, &bytes_read, nullptr)) {
        return false;
    }

    return bytes_read == size;
}

bool load_zip_entries(const std::wstring& zip_path, std::vector<ZipEntry>& entries) {
    entries.clear();

    HANDLE file = CreateFileW(
        zip_path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER file_size{};
    if (!GetFileSizeEx(file, &file_size) || file_size.QuadPart < 22) {
        CloseHandle(file);
        return false;
    }

    const ULONGLONG total_size = static_cast<ULONGLONG>(file_size.QuadPart);
    const DWORD tail_size = static_cast<DWORD>((std::min)(total_size, 65557ULL));
    const ULONGLONG tail_offset = total_size - tail_size;

    std::vector<unsigned char> tail;
    if (!read_file_slice(file, tail_offset, tail_size, tail)) {
        CloseHandle(file);
        return false;
    }

    int eocd_offset = -1;
    for (int index = static_cast<int>(tail.size()) - 22; index >= 0; --index) {
        if (read_u32(tail.data() + index) == 0x06054b50) {
            const uint16_t comment_length = read_u16(tail.data() + index + 20);
            if (static_cast<size_t>(index) + 22ULL + comment_length == tail.size()) {
                eocd_offset = index;
                break;
            }
        }
    }

    if (eocd_offset < 0) {
        CloseHandle(file);
        return false;
    }

    const unsigned char* eocd = tail.data() + eocd_offset;
    const uint32_t central_directory_size = read_u32(eocd + 12);
    const uint32_t central_directory_offset = read_u32(eocd + 16);

    if (central_directory_size == 0 ||
        central_directory_offset > total_size ||
        static_cast<ULONGLONG>(central_directory_offset) + central_directory_size > total_size) {
        CloseHandle(file);
        return false;
    }

    std::vector<unsigned char> central_directory;
    if (!read_file_slice(file, central_directory_offset, central_directory_size, central_directory)) {
        CloseHandle(file);
        return false;
    }

    CloseHandle(file);

    size_t offset = 0;
    while (offset + 46 <= central_directory.size()) {
        const unsigned char* header = central_directory.data() + offset;
        if (read_u32(header) != 0x02014b50) {
            return false;
        }

        const uint16_t flags = read_u16(header + 8);
        const uint16_t dos_time = read_u16(header + 12);
        const uint16_t dos_date = read_u16(header + 14);
        const uint16_t filename_length = read_u16(header + 28);
        const uint16_t extra_length = read_u16(header + 30);
        const uint16_t comment_length = read_u16(header + 32);

        const size_t record_size = 46ULL + filename_length + extra_length + comment_length;
        if (offset + record_size > central_directory.size()) {
            return false;
        }

        const char* filename_data = reinterpret_cast<const char*>(header + 46);
        const UINT code_page = ((flags & (1 << 11)) != 0) ? CP_UTF8 : CP_OEMCP;
        std::wstring filename = multibyte_to_wide(filename_data, filename_length, code_page);

        FILETIME modified_utc{};
        const unsigned char* extra_data = header + 46 + filename_length;
        const bool has_timestamp =
            extra_field_modified_time(extra_data, extra_length, modified_utc) ||
            dos_datetime_to_filetime(dos_date, dos_time, modified_utc);

        if (!filename.empty() && has_timestamp) {
            ZipEntry entry{};
            entry.name = normalize_entry_name(filename);
            entry.last_write_time_utc = modified_utc;
            entries.push_back(entry);
        }

        offset += record_size;
    }

    return true;
}

bool find_zip_entry_time(const std::wstring& zip_path, const std::wstring& entry_path, FILETIME& last_write_time_utc) {
    const std::wstring normalized_entry = normalize_entry_name(entry_path);
    if (normalized_entry.empty()) {
        return false;
    }

    FILETIME zip_last_write{};
    ULONGLONG zip_size = 0;
    if (!get_file_identity(zip_path, zip_last_write, zip_size)) {
        return false;
    }

    AcquireSRWLockExclusive(&g_zip_cache_lock);

    if (g_zip_cache_path != zip_path ||
        filetime_to_ull(g_zip_cache_last_write) != filetime_to_ull(zip_last_write) ||
        g_zip_cache_size != zip_size) {
        std::vector<ZipEntry> entries;
        if (!load_zip_entries(zip_path, entries)) {
            g_zip_cache_path.clear();
            g_zip_cache_entries.clear();
            g_zip_cache_last_write = {};
            g_zip_cache_size = 0;
            ReleaseSRWLockExclusive(&g_zip_cache_lock);
            return false;
        }

        g_zip_cache_path = zip_path;
        g_zip_cache_last_write = zip_last_write;
        g_zip_cache_size = zip_size;
        g_zip_cache_entries = std::move(entries);
    }

    bool found = false;
    for (const ZipEntry& entry : g_zip_cache_entries) {
        if (entry.name == normalized_entry) {
            last_write_time_utc = entry.last_write_time_utc;
            found = true;
            break;
        }
    }

    ReleaseSRWLockExclusive(&g_zip_cache_lock);
    return found;
}

bool seconds_since_filetime(const FILETIME& last_write_time_utc, double& seconds) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);

    const ULONGLONG now_ticks = filetime_to_ull(now);
    const ULONGLONG write_ticks = filetime_to_ull(last_write_time_utc);

    if (write_ticks >= now_ticks) {
        seconds = 0.0;
        return true;
    }

    seconds = static_cast<double>(now_ticks - write_ticks) / 10000000.0;
    return true;
}

bool seconds_since_last_write(const wchar_t* filename, double& seconds) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (GetFileAttributesExW(filename, GetFileExInfoStandard, &attributes)) {
        return seconds_since_filetime(attributes.ftLastWriteTime, seconds);
    }

    std::wstring virtual_path = filename;
    std::wstring zip_path;
    std::wstring entry_path;

    if (!split_zip_virtual_path(virtual_path, zip_path, entry_path)) {
        virtual_path = combine_current_path(virtual_path);
        split_zip_virtual_path(virtual_path, zip_path, entry_path);
    }

    FILETIME entry_time{};
    if (!zip_path.empty() && find_zip_entry_time(zip_path, entry_path, entry_time)) {
        return seconds_since_filetime(entry_time, seconds);
    }

    return false;
}

double convert_units(double seconds, int unit_index) {
    switch (unit_index) {
        case 0:
            return seconds;
        case 1:
            return seconds / SECONDS_PER_MINUTE;
        case 2:
            return seconds / SECONDS_PER_HOUR;
        case 3:
            return seconds / SECONDS_PER_DAY;
        case 4:
            return seconds / SECONDS_PER_WEEK;
        case 5:
            return seconds / SECONDS_PER_MONTH;
        case 6:
            return seconds / SECONDS_PER_YEAR;
        default:
            return seconds;
    }
}

double unit_seconds_multiplier(int unit_index) {
    switch (unit_index) {
        case 0:
            return 1.0;
        case 1:
            return SECONDS_PER_MINUTE;
        case 2:
            return SECONDS_PER_HOUR;
        case 3:
            return SECONDS_PER_DAY;
        case 4:
            return SECONDS_PER_WEEK;
        case 5:
            return SECONDS_PER_MONTH;
        case 6:
            return SECONDS_PER_YEAR;
        default:
            return 1.0;
    }
}

struct DisplayAge {
    double value;
    const wchar_t* suffix_w;
    const char* suffix_a;
};

DisplayAge auto_display_age(double seconds) {
    if (seconds < SECONDS_PER_MINUTE) {
        return {seconds, L"sec", "sec"};
    }

    if (seconds < SECONDS_PER_HOUR) {
        return {seconds / SECONDS_PER_MINUTE, L"min", "min"};
    }

    if (seconds < SECONDS_PER_DAY) {
        return {seconds / SECONDS_PER_HOUR, L"hr", "hr"};
    }

    if (seconds < SECONDS_PER_WEEK) {
        return {seconds / SECONDS_PER_DAY, L"d", "d"};
    }

    if (seconds < SECONDS_PER_MONTH) {
        return {seconds / SECONDS_PER_WEEK, L"wk", "wk"};
    }

    if (seconds < SECONDS_PER_YEAR) {
        return {seconds / SECONDS_PER_MONTH, L"mo", "mo"};
    }

    return {seconds / SECONDS_PER_YEAR, L"yr", "yr"};
}

void write_display_string_w(void* field_value, int maxlen, double numeric_value, int unit_index) {
    if (maxlen <= static_cast<int>(sizeof(double) + sizeof(wchar_t))) {
        return;
    }

    wchar_t* text = reinterpret_cast<wchar_t*>(static_cast<char*>(field_value) + sizeof(double));
    const int chars = (maxlen - static_cast<int>(sizeof(double))) / static_cast<int>(sizeof(wchar_t));
    if (chars <= 0) {
        return;
    }

    const double seconds = numeric_value * unit_seconds_multiplier(unit_index);
    const DisplayAge display = auto_display_age(seconds);
    swprintf_s(text, static_cast<size_t>(chars), L"%.0f %s", std::round(display.value), display.suffix_w);
}

void write_display_string_a(void* field_value, int maxlen, double numeric_value, int unit_index) {
    if (maxlen <= static_cast<int>(sizeof(double) + sizeof(char))) {
        return;
    }

    char* text = static_cast<char*>(field_value) + sizeof(double);
    const int chars = maxlen - static_cast<int>(sizeof(double));
    if (chars <= 0) {
        return;
    }

    const double seconds = numeric_value * unit_seconds_multiplier(unit_index);
    const DisplayAge display = auto_display_age(seconds);
    sprintf_s(text, static_cast<size_t>(chars), "%.0f %s", std::round(display.value), display.suffix_a);
}

int get_value_w(const wchar_t* filename, int field_index, int unit_index, void* field_value) {
    if (field_index != FIELD_AGE) {
        return ft_nosuchfield;
    }

    if (filename == nullptr || field_value == nullptr) {
        return ft_fileerror;
    }

    double seconds = 0.0;
    if (!seconds_since_last_write(filename, seconds)) {
        return ft_fileerror;
    }

    *static_cast<double*>(field_value) = convert_units(seconds, unit_index);
    return ft_numeric_floating;
}

}  // namespace

extern "C" int __stdcall ContentGetSupportedField(
    int field_index,
    char* field_name,
    char* units,
    int maxlen
) {
    if (field_index != FIELD_AGE) {
        return ft_nomorefields;
    }

    copy_string(field_name, maxlen, "Age");
    copy_string(units, maxlen, UNITS_A);
    return ft_numeric_floating;
}

extern "C" int __stdcall ContentGetValueW(
    wchar_t* filename,
    int field_index,
    int unit_index,
    void* field_value,
    int maxlen,
    int /* flags */
) {
    const int result = get_value_w(filename, field_index, unit_index, field_value);
    if (result == ft_numeric_floating) {
        write_display_string_w(field_value, maxlen, *static_cast<double*>(field_value), unit_index);
    }

    return result;
}

extern "C" int __stdcall ContentGetValue(
    char* filename,
    int field_index,
    int unit_index,
    void* field_value,
    int maxlen,
    int /* flags */
) {
    if (filename == nullptr) {
        return ft_fileerror;
    }

    const int required = MultiByteToWideChar(CP_ACP, 0, filename, -1, nullptr, 0);
    if (required <= 0) {
        return ft_fileerror;
    }

    wchar_t* wide_filename = new (std::nothrow) wchar_t[required];
    if (wide_filename == nullptr) {
        return ft_fileerror;
    }

    const int converted = MultiByteToWideChar(CP_ACP, 0, filename, -1, wide_filename, required);
    if (converted <= 0) {
        delete[] wide_filename;
        return ft_fileerror;
    }

    const int result = get_value_w(wide_filename, field_index, unit_index, field_value);
    if (result == ft_numeric_floating) {
        write_display_string_a(field_value, maxlen, *static_cast<double*>(field_value), unit_index);
    }

    delete[] wide_filename;
    return result;
}

extern "C" int __stdcall ContentGetDefaultSortOrder(int field_index) {
    if (field_index != FIELD_AGE) {
        return 1;
    }

    return 1;
}

extern "C" void __stdcall ContentSendStateInformationW(int state, wchar_t* path) {
    if (state == contst_readnewdir) {
        set_current_path(path);
    }
}

extern "C" void __stdcall ContentSendStateInformation(int state, char* path) {
    if (state != contst_readnewdir || path == nullptr) {
        return;
    }

    const int required = MultiByteToWideChar(CP_ACP, 0, path, -1, nullptr, 0);
    if (required <= 0) {
        return;
    }

    wchar_t* wide_path = new (std::nothrow) wchar_t[required];
    if (wide_path == nullptr) {
        return;
    }

    if (MultiByteToWideChar(CP_ACP, 0, path, -1, wide_path, required) > 0) {
        set_current_path(wide_path);
    }

    delete[] wide_path;
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID) {
    return TRUE;
}
