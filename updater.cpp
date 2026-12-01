#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <cwchar>
#include <cwctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct RepoConfig {
    std::wstring name;
    std::wstring url;
    fs::path path;
};

struct Settings {
    unsigned pollSeconds = 2;
    unsigned startupDelaySeconds = 8;
    bool backupLegacyFolders = true;
    std::vector<RepoConfig> repositories;
};

struct ProcessResult {
    DWORD exitCode = static_cast<DWORD>(-1);
    std::wstring output;
    DWORD systemError = ERROR_SUCCESS;
};

std::mutex g_logMutex;
fs::path g_logPath;

std::wstring Trim(std::wstring value) {
    const auto first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return L"";
    const auto last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string ToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring FromUtf8(const std::string& value) {
    if (value.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (size <= 0) {
        codePage = CP_ACP;
        flags = 0;
        size = MultiByteToWideChar(codePage, flags, value.data(), static_cast<int>(value.size()), nullptr, 0);
    }
    if (size <= 0) return L"";
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(codePage, flags, value.data(), static_cast<int>(value.size()), result.data(), size);
    return result;
}

std::wstring Timestamp() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    std::wostringstream value;
    value << std::setfill(L'0') << std::setw(4) << time.wYear
          << std::setw(2) << time.wMonth << std::setw(2) << time.wDay << L'-'
          << std::setw(2) << time.wHour << std::setw(2) << time.wMinute << std::setw(2) << time.wSecond;
    return value.str();
}

void Log(const std::wstring& message) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::error_code ec;
    fs::create_directories(g_logPath.parent_path(), ec);
    std::ofstream file(g_logPath, std::ios::binary | std::ios::app);
    if (!file) return;
    file << "[" << ToUtf8(Timestamp()) << "] " << ToUtf8(message) << "\r\n";
}

fs::path GetExecutableDirectory() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return fs::current_path();
    return fs::path(std::wstring(buffer.data(), length)).parent_path();
}

std::wstring ExpandEnvironment(const std::wstring& value) {
    const DWORD required = ExpandEnvironmentStringsW(value.c_str(), nullptr, 0);
    if (required == 0) return value;
    std::vector<wchar_t> buffer(required);
    const DWORD written = ExpandEnvironmentStringsW(value.c_str(), buffer.data(), required);
    if (written == 0 || written > required) return value;
    return std::wstring(buffer.data());
}

std::wstring GetEnvironmentValue(const wchar_t* name) {
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0) return L"";
    std::vector<wchar_t> buffer(required);
    const DWORD written = GetEnvironmentVariableW(name, buffer.data(), required);
    if (written == 0 || written >= required) return L"";
    return std::wstring(buffer.data(), written);
}

std::wstring ErrorMessage(const std::error_code& error) {
    return FromUtf8(error.message());
}

bool ParseBool(const std::wstring& value, bool fallback) {
    std::wstring normalized = value;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    if (normalized == L"true" || normalized == L"1" || normalized == L"yes") return true;
    if (normalized == L"false" || normalized == L"0" || normalized == L"no") return false;
    return fallback;
}

unsigned ParseUnsigned(const std::wstring& value, unsigned fallback) {
    try {
        const unsigned long parsed = std::stoul(value);
        return parsed > 0 && parsed <= 3600 ? static_cast<unsigned>(parsed) : fallback;
    } catch (...) {
        return fallback;
    }
}

bool LoadSettings(const fs::path& iniPath, Settings& settings) {
    std::ifstream file(iniPath, std::ios::binary);
    if (!file) {
        Log(L"Не знайдено updater.ini: " + iniPath.wstring());
        return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }

    std::map<std::wstring, std::wstring> values;
    std::wistringstream lines(FromUtf8(bytes));
    std::wstring line;
    while (std::getline(lines, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == L'#' || line[0] == L';' || (line[0] == L'[' && line.back() == L']')) continue;
        const auto equals = line.find(L'=');
        if (equals == std::wstring::npos) continue;
        values[Trim(line.substr(0, equals))] = Trim(line.substr(equals + 1));
    }

    if (values.count(L"poll_interval_seconds"))
        settings.pollSeconds = ParseUnsigned(values[L"poll_interval_seconds"], settings.pollSeconds);
    if (values.count(L"startup_delay_seconds"))
        settings.startupDelaySeconds = ParseUnsigned(values[L"startup_delay_seconds"], settings.startupDelaySeconds);
    if (values.count(L"backup_legacy_folders"))
        settings.backupLegacyFolders = ParseBool(values[L"backup_legacy_folders"], settings.backupLegacyFolders);

    const fs::path base = iniPath.parent_path();
    const auto addRepo = [&](const wchar_t* prefix, const wchar_t* name) -> bool {
        const std::wstring urlKey = std::wstring(prefix) + L"_url";
        const std::wstring pathKey = std::wstring(prefix) + L"_path";
        if (!values.count(urlKey) || !values.count(pathKey) || values[urlKey].empty() || values[pathKey].empty()) {
            Log(L"У updater.ini немає параметрів " + std::wstring(prefix) + L"_url / " + std::wstring(prefix) + L"_path");
            return false;
        }
        fs::path repoPath(ExpandEnvironment(values[pathKey]));
        if (repoPath.is_relative()) repoPath = base / repoPath;
        settings.repositories.push_back({name, values[urlKey], repoPath.lexically_normal()});
        return true;
    };

    return addRepo(L"client", L"Minecraft client") && addRepo(L"site", L"website");
}

std::wstring QuoteArgument(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) return argument;
    std::wstring result = L"\"";
    size_t backslashes = 0;
    for (wchar_t ch : argument) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
            backslashes = 0;
        } else {
            result.append(backslashes, L'\\');
            backslashes = 0;
            result.push_back(ch);
        }
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

ProcessResult RunProcess(const std::vector<std::wstring>& arguments, const fs::path& workingDirectory) {
    ProcessResult result;
    if (arguments.empty()) return result;

    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
        result.systemError = GetLastError();
        return result;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    std::wstring commandLine;
    for (const auto& argument : arguments) {
        if (!commandLine.empty()) commandLine.push_back(L' ');
        commandLine += QuoteArgument(argument);
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = writePipe;
    startup.hStdError = writePipe;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr,
                                        workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
                                        &startup, &process);
    CloseHandle(writePipe);
    if (!created) {
        result.systemError = GetLastError();
        CloseHandle(readPipe);
        return result;
    }

    char buffer[4096];
    DWORD bytesRead = 0;
    std::string output;
    while (ReadFile(readPipe, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
        output.append(buffer, bytesRead);
    }
    CloseHandle(readPipe);
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &result.exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    result.output = Trim(FromUtf8(output));
    return result;
}

ProcessResult RunGit(const std::vector<std::wstring>& args, const fs::path& workingDirectory = {}) {
    std::vector<std::wstring> fullArgs{L"git"};
    fullArgs.insert(fullArgs.end(), args.begin(), args.end());
    return RunProcess(fullArgs, workingDirectory);
}

bool IsGitRepository(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path / L".git", ec);
}

std::wstring NormalizeUrl(std::wstring value) {
    value = Trim(value);
    std::transform(value.begin(), value.end(), value.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    while (!value.empty() && value.back() == L'/') value.pop_back();
    if (value.size() >= 4 && value.substr(value.size() - 4) == L".git") value.erase(value.size() - 4);
    return value;
}

fs::path MakeSiblingName(const fs::path& path, const std::wstring& suffix) {
    fs::path candidate(path.wstring() + suffix + L"-" + Timestamp());
    unsigned counter = 1;
    while (fs::exists(candidate)) candidate = fs::path(path.wstring() + suffix + L"-" + Timestamp() + L"-" + std::to_wstring(counter++));
    return candidate;
}

void SyncRepository(const RepoConfig& repo, bool backupLegacyFolders) {
    std::error_code ec;
    fs::create_directories(repo.path.parent_path(), ec);
    if (ec) {
        Log(L"Не вдалося створити папку для " + repo.name + L": " + ErrorMessage(ec));
        return;
    }

    if (IsGitRepository(repo.path)) {
        ProcessResult remote = RunGit({L"-C", repo.path.wstring(), L"remote", L"get-url", L"origin"});
        if (remote.exitCode != 0 || NormalizeUrl(remote.output) != NormalizeUrl(repo.url)) {
            Log(L"Пропускаю " + repo.name + L": origin не збігається з налаштованим URL. " + remote.output);
            return;
        }
        ProcessResult status = RunGit({L"-C", repo.path.wstring(), L"status", L"--porcelain", L"--untracked-files=all"});
        if (status.exitCode != 0) {
            Log(L"Не вдалося перевірити Git-стан " + repo.name + L": " + status.output);
            return;
        }
        if (!status.output.empty()) {
            Log(L"Пропускаю " + repo.name + L": є локальні зміни або незбережені файли. Збережіть їх, закомітьте та запуште або розберіться з ними перед наступним запуском IntelliJ.");
            return;
        }
        ProcessResult pull = RunGit({L"-C", repo.path.wstring(), L"pull", L"--ff-only"});
        if (pull.exitCode == 0) Log(L"Оновлено " + repo.name + L": " + pull.output);
        else Log(L"Не вдалося оновити " + repo.name + L": " + pull.output);
        return;
    }

    fs::path backup;
    if (fs::exists(repo.path, ec)) {
        const bool emptyDirectory = fs::is_directory(repo.path, ec) && fs::is_empty(repo.path, ec);
        if (ec) {
            Log(L"Не вдалося прочитати папку " + repo.path.wstring() + L": " + ErrorMessage(ec));
            return;
        }
        if (!emptyDirectory) {
            if (!backupLegacyFolders) {
                Log(L"Пропускаю " + repo.name + L": папка існує, але не є Git-клоном. Увімкніть backup_legacy_folders або задайте інший шлях.");
                return;
            }
            backup = MakeSiblingName(repo.path, L".backup");
            fs::rename(repo.path, backup, ec);
            if (ec) {
                Log(L"Не вдалося зберегти стару папку " + repo.name + L": " + ErrorMessage(ec));
                return;
            }
            Log(L"Стару папку " + repo.name + L" збережено як " + backup.wstring());
        }
    }

    ProcessResult clone = RunGit({L"clone", repo.url, repo.path.wstring()});
    if (clone.exitCode == 0) {
        Log(L"Завантажено " + repo.name + L": " + clone.output);
        return;
    }

    Log(L"Не вдалося клонувати " + repo.name + L": " + clone.output);
    if (!backup.empty()) {
        if (fs::exists(repo.path, ec)) {
            fs::path failed = MakeSiblingName(repo.path, L".failed");
            fs::rename(repo.path, failed, ec);
            if (!ec) Log(L"Невдале завантаження збережено як " + failed.wstring());
        }
        ec.clear();
        fs::rename(backup, repo.path, ec);
        if (ec) Log(L"Не вдалося повернути стару папку " + repo.name + L": " + ErrorMessage(ec));
        else Log(L"Повернув стару папку " + repo.name + L" після помилки завантаження.");
    }
}

bool IsIdeaRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"idea64.exe") == 0 || _wcsicmp(entry.szExeFile, L"idea.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

void UpdateAll(const Settings& settings) {
    Log(L"Виявлено запуск IntelliJ IDEA. Починаю перевірку репозиторіїв.");
    for (const auto& repo : settings.repositories) SyncRepository(repo, settings.backupLegacyFolders);
    Log(L"Перевірку репозиторіїв завершено.");
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    const std::wstring localAppData = GetEnvironmentValue(L"LOCALAPPDATA");
    if (!localAppData.empty()) {
        g_logPath = fs::path(localAppData) / L"FounderUpdater" / L"updater.log";
    } else {
        g_logPath = GetExecutableDirectory() / L"updater.log";
    }

    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\FounderUpdater_Tarasproger");
    if (!instanceMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (instanceMutex) CloseHandle(instanceMutex);
        return 0;
    }

    const fs::path iniPath = GetExecutableDirectory() / L"updater.ini";
    Settings settings;
    if (!LoadSettings(iniPath, settings)) return 1;
    if (RunGit({L"--version"}).exitCode != 0) {
        Log(L"Git не знайдено. Встановіть Git for Windows і перевірте, що git.exe доступний у PATH.");
        return 2;
    }

    bool wasRunning = IsIdeaRunning();
    if (wasRunning) {
        Sleep(settings.startupDelaySeconds * 1000);
        UpdateAll(settings);
    }
    for (;;) {
        Sleep(settings.pollSeconds * 1000);
        const bool isRunning = IsIdeaRunning();
        if (isRunning && !wasRunning) {
            Sleep(settings.startupDelaySeconds * 1000);
            if (IsIdeaRunning()) UpdateAll(settings);
        }
        wasRunning = isRunning;
    }
}
