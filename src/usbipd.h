#pragma once

#include <windows.h>
#include <string>
#include <vector>

namespace usbipd {

struct Device {
    std::wstring busId;
    std::wstring description;
    std::wstring instanceId;
    std::wstring persistedGuid;
    std::wstring clientIp;
    bool forced = false;

    std::wstring hardwareId() const;
    std::wstring state() const;
    bool canBind() const;
    bool canUnbind() const;
};

struct ProcessResult {
    DWORD exitCode = 0;
    std::string output;
};

std::wstring fromUtf8(const std::string& text);
std::wstring quoteArgument(const std::wstring& argument);
std::wstring findExecutable();
std::vector<Device> parseState(const std::string& json);
std::vector<std::wstring> actionArguments(const Device& device, bool bind);
ProcessResult run(const std::wstring& executable, const std::vector<std::wstring>& arguments,
                  DWORD timeoutMs = 30000);

}
