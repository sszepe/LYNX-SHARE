#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <vector>
#include <exception>
#include <stdexcept>
using Test = void (*)();
std::vector<std::pair<const char*, Test>>& tests() { static std::vector<std::pair<const char*, Test>> t; return t; }
struct Register { Register(const char* name, Test f) { tests().emplace_back(name,f); } };
#define TEST(n) void n(); Register r_##n(#n,n); void n()
#define CHECK(cond) do { if (!(cond)) { std::cerr << __FILE__ << ':' << __LINE__ << ": " #cond << '\n'; throw std::runtime_error("check failed"); } } while(false)
#include "VfxArpTests.inc"
#include "VfxPitchTests.inc"
#include "VfxTimingTests.inc"
#include "VfxPerformanceTests.inc"
#include "VfxGenerativeTests.inc"
#include "VfxChainTests.inc"
#include "VfxV7Tests.inc"
#include "VfxV8Tests.inc"
#include "VfxV9Tests.inc"
#include "VfxV9PatcherTests.inc"
#include "VfxV10Tests.inc"
#include "VfxV11Tests.inc"
#include "VfxV12Tests.inc"
int main() { int fails=0; for(auto [name,f]:tests()) { try { f(); std::cout << "PASS " << name << '\n'; } catch(...) { ++fails; std::cout << "FAIL " << name << '\n'; } } std::cout << tests().size()-fails << '/' << tests().size() << " passed\n"; return fails?1:0; }
