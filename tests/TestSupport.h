#pragma once
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>

/*
    提供 C++ 测试共用的断言和临时目录工具。
    CHECK 在断言失败时报告文件名、行号和表达式，TempDirectory 为测试创建独立目录。
*/

#define CHECK(x) do{ if (!(x)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " check failed: " #x); } while (false)
struct TempDirectory{
    std::string path;
    TempDirectory(){
        char name[] = "/tmp/audioplay-test-XXXXXX";
        const char* p = ::mkdtemp(name);
        CHECK(p);
        path = p;
    }
};
