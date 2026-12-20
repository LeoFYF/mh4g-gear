#pragma once
#include "wardrobe.hpp"
#include <fstream>
#include <map>
#include <array>
#include <cstring>
#include "gear4g.hpp"
static thread_local unsigned boxBits;
namespace mh4n::cfg { std::array<unsigned char,32> Sha256(const unsigned char*,size_t); }
#include "gearstore.hpp"
