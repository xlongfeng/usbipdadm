#include "usbipd.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <utility>

namespace usbipd {
namespace {

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return value_; }
private:
    HANDLE value_;
};

[[noreturn]] void windowsError(const char* operation) {
    throw std::runtime_error(std::string(operation) + " failed (Windows error " +
                             std::to_string(GetLastError()) + ").");
}

std::wstring field(const nlohmann::json& object, const char* name) {
    const auto value = object.find(name);
    if (value == object.end() || value->is_null()) return {};
    return fromUtf8(value->get<std::string>());
}

bool validBusId(const std::wstring& id) {
    const auto dash = id.find(L'-');
    return dash != std::wstring::npos && dash > 0 && dash + 1 < id.size() &&
           id.find(L'-', dash + 1) == std::wstring::npos &&
           std::all_of(id.begin(), id.end(), [](wchar_t c) {
               return c == L'-' || (c >= L'0' && c <= L'9');
           });
}

bool validGuid(const std::wstring& id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != L'-') return false;
        } else if (!((id[i] >= L'0' && id[i] <= L'9') ||
                     (id[i] >= L'a' && id[i] <= L'f') ||
                     (id[i] >= L'A' && id[i] <= L'F'))) return false;
    }
    return true;
}

}

std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                          static_cast<int>(text.size()), nullptr, 0);
    if (!count) throw std::runtime_error("usbipd returned invalid UTF-8.");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), count);
    return result;
}

std::wstring quoteArgument(const std::wstring& argument) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t c : argument) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        result.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        result += c;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}

std::wstring findExecutable() {
    wchar_t directory[32768]{};
    const DWORD length = GetEnvironmentVariableW(L"ProgramW6432", directory, 32768);
    if (length > 0 && length < 32768) {
        const std::wstring path = std::wstring(directory) + L"\\usbipd-win\\usbipd.exe";
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return path;
    }
    // Search only PATH, not the elevated process's current directory.
    const DWORD size = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (size) {
        std::wstring path(size, L'\0');
        GetEnvironmentVariableW(L"PATH", path.data(), size);
        const DWORD found = SearchPathW(path.c_str(), L"usbipd.exe", nullptr, 32768,
                                        directory, nullptr);
        if (found > 0 && found < 32768) return directory;
    }
    return {};
}

std::wstring Device::hardwareId() const {
    std::wstring upper = instanceId;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towupper(c));
    });
    const auto vid = upper.find(L"VID_");
    const auto pid = upper.find(L"PID_");
    if (vid == std::wstring::npos || pid == std::wstring::npos ||
        vid + 8 > upper.size() || pid + 8 > upper.size()) return L"-";
    return upper.substr(vid + 4, 4) + L":" + upper.substr(pid + 4, 4);
}

std::wstring Device::state() const {
    if (busId.empty())
        return persistedGuid.empty() ? L"Disconnected (not shared)" : L"Disconnected (shared)";
    if (!clientIp.empty()) return L"Attached";
    if (!persistedGuid.empty()) return forced ? L"Shared (forced)" : L"Shared";
    return L"Not shared";
}

bool Device::canBind() const { return validBusId(busId) && persistedGuid.empty(); }
bool Device::canUnbind() const { return validGuid(persistedGuid); }

std::vector<Device> parseState(const std::string& text) {
    const auto root = nlohmann::json::parse(text);
    const auto& devices = root.at("Devices");
    if (!devices.is_array()) throw std::runtime_error("Devices must be a JSON array.");
    std::vector<Device> result;
    for (const auto& item : devices) {
        if (!item.is_object()) throw std::runtime_error("Invalid device entry.");
        Device device;
        device.busId = field(item, "BusId");
        device.description = field(item, "Description");
        device.instanceId = field(item, "InstanceId");
        device.persistedGuid = field(item, "PersistedGuid");
        device.clientIp = field(item, "ClientIPAddress");
        device.forced = item.value("IsForced", false);
        result.push_back(std::move(device));
    }
    return result;
}

std::vector<std::wstring> actionArguments(const Device& device, bool bind) {
    if (bind) {
        if (!device.canBind()) throw std::runtime_error("Device cannot be bound.");
        return {L"bind", L"--busid", device.busId};
    }

    if (!device.canUnbind()) throw std::runtime_error("Device cannot be unbound.");
    if (validBusId(device.busId)) return {L"unbind", L"--busid", device.busId};
    return {L"unbind", L"--guid", device.persistedGuid};
}

ProcessResult run(const std::wstring& executable, const std::vector<std::wstring>& arguments,
                  DWORD timeoutMs) {
    if (executable.empty()) throw std::runtime_error("Select usbipd.exe first.");
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE rawRead = nullptr, rawWrite = nullptr;
    if (!CreatePipe(&rawRead, &rawWrite, &security, 0)) windowsError("CreatePipe");
    Handle read(rawRead), write(rawWrite);
    if (!SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0))
        windowsError("SetHandleInformation");
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &security, OPEN_EXISTING, 0, nullptr));
    if (input.get() == INVALID_HANDLE_VALUE) windowsError("Open NUL");
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.get()) windowsError("CreateJobObject");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                 &limits, sizeof(limits))) windowsError("SetInformationJobObject");

    std::wstring command = quoteArgument(executable);
    for (const auto& argument : arguments) command += L" " + quoteArgument(argument);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input.get();
    startup.hStdOutput = write.get();
    startup.hStdError = write.get();
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr,
                        &startup, &process)) windowsError("Start usbipd");
    Handle processHandle(process.hProcess), threadHandle(process.hThread);
    if (!AssignProcessToJobObject(job.get(), processHandle.get())) {
        const DWORD error = GetLastError();
        TerminateProcess(processHandle.get(), 1);
        throw std::runtime_error("AssignProcessToJobObject failed (Windows error " +
                                 std::to_string(error) + ").");
    }
    if (ResumeThread(threadHandle.get()) == static_cast<DWORD>(-1))
        windowsError("ResumeThread");

    ProcessResult result;
    const ULONGLONG start = GetTickCount64();
    bool exited = false;
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(read.get(), nullptr, 0, nullptr, &available, nullptr))
            windowsError("Read usbipd output");
        if (available) {
            char buffer[4096];
            DWORD bytes = 0;
            if (!ReadFile(read.get(), buffer, std::min<DWORD>(available, sizeof(buffer)),
                          &bytes, nullptr)) windowsError("ReadFile");
            result.output.append(buffer, bytes);
            if (result.output.size() > 4 * 1024 * 1024)
                throw std::runtime_error("usbipd output exceeded 4 MiB.");
        } else if (exited) {
            break;
        } else {
            const DWORD wait = WaitForSingleObject(processHandle.get(), 10);
            if (wait == WAIT_FAILED) windowsError("WaitForSingleObject");
            exited = wait == WAIT_OBJECT_0;
        }
        if (GetTickCount64() - start >= timeoutMs)
            throw std::runtime_error("usbipd timed out; its process was stopped.");
    }
    if (!GetExitCodeProcess(processHandle.get(), &result.exitCode))
        windowsError("GetExitCodeProcess");
    return result;
}

}
