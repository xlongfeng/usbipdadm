#include <nlohmann/json.hpp>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>

int main(int argc, char** argv) {
    const char* path = std::getenv("USBIPD_TEST_STATE");
    if (!path || argc < 2) return 1;
    struct Trace {
        std::string path;
        explicit Trace(const char* state) : path(std::string(state) + ".events") {
            std::ofstream(path, std::ios::app) << "start\n";
        }
        ~Trace() { std::ofstream(path, std::ios::app) << "stop\n"; }
    } trace(path);
    std::ifstream input(path);
    auto root = nlohmann::json::parse(input);
    input.close();
    std::ofstream log(std::string(path) + ".log", std::ios::app);
    log << argv[1] << '\n';
    log.close();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    if (std::string(argv[1]) == "state") {
        std::ofstream times(std::string(path) + ".times", std::ios::app);
        times << std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count() << '\n';
        std::cout << root.dump();
        return 0;
    }
    if (argc != 4) return 2;
    auto& devices = root["Devices"];
    for (auto it = devices.begin(); it != devices.end(); ++it) {
        const char* key = std::string(argv[2]) == "--guid" ? "PersistedGuid" : "BusId";
        if ((*it)[key].is_null() || (*it)[key].get<std::string>() != argv[3]) continue;
        if (std::string(argv[1]) == "bind") {
            (*it)["PersistedGuid"] = "12345678-1234-1234-1234-123456789abc";
        } else if (std::string(argv[1]) == "unbind") {
            if ((*it)["BusId"].is_null()) devices.erase(it);
            else {
                (*it)["PersistedGuid"] = nullptr;
                (*it)["ClientIPAddress"] = nullptr;
            }
        } else return 3;
        std::ofstream output(path);
        output << root.dump();
        return 0;
    }
    return 4;
}
