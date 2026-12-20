#pragma once
#include <array>
#include <filesystem>
#include <string>
namespace wardrobe {
inline std::filesystem::path homePath;
using Kit=std::array<unsigned char,168>;
using Looks=std::array<unsigned,6>;
struct Frame {
 int slot=0;
 Kit kit{};
 unsigned ticket=0,generation=0;
 char sex=0;
 bool visible=false;
 std::string status;
};
enum Action { NONE, CHANGE, RESET, STORE, RECALL };
struct Request { unsigned generation=0; Action action=NONE; int slot=0; unsigned model=0; };
void publish(const Frame&);
Request take();
}

namespace wardrobe {
inline std::atomic<bool> topActive{false};
inline std::atomic<int> hover{-1};
inline std::atomic<unsigned long long> marks{0};
inline std::atomic<int> point{-1},click{-1};
inline std::atomic<int> menuMode{-1};
inline std::atomic<int> bookPos{-1},answer{-1},request{-1};
}
