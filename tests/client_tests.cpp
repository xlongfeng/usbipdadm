#include "usbipd.h"

#include <iostream>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class Function>
void throws(Function function, const char* message) {
    try { function(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--child") {
        std::cout << "captured stdout\n";
        std::cerr << "captured stderr\n";
        return 7;
    }
    if (argc > 1 && std::string(argv[1]) == "--sleep") {
        Sleep(5000);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--args") {
        check(argc == 5, "child argument count");
        check(std::string(argv[2]).empty(), "empty argument");
        check(std::string(argv[3]) == "a b\"c", "space and quote argument");
        check(std::string(argv[4]) == "C:\\path with space\\", "trailing slash argument");
        return 0;
    }
    try {
        auto devices = usbipd::parseState(R"({"Devices":[
            {"BusId":null,"Description":"Offline","PersistedGuid":"12345678-1234-1234-1234-123456789abc"},
            {"BusId":"2-3","Description":"Camera \u00e9","InstanceId":"USB\\VID_30c9&PID_003a\\X",
             "PersistedGuid":null,"ClientIPAddress":null,"IsForced":false},
            {"BusId":"2-1","Description":"Serial","PersistedGuid":"12345678-1234-1234-1234-123456789abc",
             "ClientIPAddress":"127.0.0.1","IsForced":false}
        ]})");
        check(devices.size() == 3, "parse device count");
        check(devices[0].description == L"Offline" && devices[1].busId == L"2-3" &&
              devices[2].busId == L"2-1", "JSON array order preserved");
        check(devices[2].state() == L"Attached", "attached state");
        check(devices[1].description == L"Camera \u00e9", "Unicode description");
        check(devices[1].hardwareId() == L"30C9:003A", "hardware ID");
        check(devices[1].canBind() && !devices[1].canUnbind(), "bind eligibility");
        check(usbipd::actionArguments(devices[1], true) ==
              std::vector<std::wstring>{L"bind", L"--busid", L"2-3"}, "bind command");
        check(usbipd::actionArguments(devices[2], false)[1] == L"--busid", "connected unbind");
        check(devices[0].state() == L"Disconnected (shared)", "offline state");
        check(usbipd::actionArguments(devices[0], false)[1] == L"--guid", "offline unbind");
        throws([&] { usbipd::actionArguments(devices[0], true); }, "offline bind rejected");
        devices[1].busId = L"2-3 --all";
        check(!devices[1].canBind(), "invalid bus ID rejected");
        devices[0].persistedGuid = L"not-a-guid";
        check(!devices[0].canUnbind(), "invalid GUID rejected");
        devices[2].clientIp.clear();
        devices[2].forced = true;
        check(devices[2].state() == L"Shared (forced)", "forced state");
        check(usbipd::parseState("{\"Devices\":[]}").empty(), "empty list");
        throws([] { usbipd::parseState("{}"); }, "missing Devices rejected");
        throws([] { usbipd::parseState("{\"Devices\":{}}"); }, "non-array rejected");
        throws([] { usbipd::parseState("{\"Devices\":[{\"BusId\":4}]}"); }, "invalid type rejected");
        throws([] { usbipd::fromUtf8("\xff"); }, "invalid UTF-8 rejected");

        wchar_t self[32768]{};
        check(GetModuleFileNameW(nullptr, self, 32768) != 0, "get test path");
        auto process = usbipd::run(self, {L"--child"});
        check(process.exitCode == 7, "exit code preserved");
        check(process.output.find("captured stdout") != std::string::npos &&
              process.output.find("captured stderr") != std::string::npos, "capture both streams");
        check(usbipd::run(self, {L"--args", L"", L"a b\"c", L"C:\\path with space\\"}).exitCode == 0,
              "argument quoting round trip");
        throws([&] { usbipd::run(self, {L"--sleep"}, 100); }, "timeout enforced");
        throws([] { usbipd::run(L"C:\\nonexistent-usbipd-test.exe", {}); }, "missing executable");
        if (argc > 1 && std::string(argv[1]) == "--live") {
            const auto exe = usbipd::findExecutable();
            check(!exe.empty(), "find installed usbipd");
            const auto state = usbipd::run(exe, {L"state"});
            check(state.exitCode == 0, "live state command");
            std::cout << "Live devices: " << usbipd::parseState(state.output).size() << '\n';
        }
        std::cout << "All tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
