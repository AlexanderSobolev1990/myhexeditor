//----------------------------------------------------------------------------------------------------------------------
/// \file support.hpp
/// \brief Независимые эталонные проверки и временное окружение тестов

#pragma once

#include "analysis/analysis.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <unistd.h>

using namespace myhexeditor;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if( !(condition) ) {                                                                                           \
            throw Error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": " #condition);                     \
        }                                                                                                              \
    } while( false )

template <class F> void expectError(F function)
{
    bool caught = false;
    try {
        function();
    } catch( const std::exception & ) {
        caught = true;
    }
    CHECK(caught);
}

struct Temporary
{
    std::string path;
    Temporary()
    {
        char pattern[] = "/tmp/myhexeditor-test-XXXXXX";
        const auto *directory = ::mkdtemp(pattern);
        if( !directory ) {
            throw Error("mkdtemp failed");
        }
        path = directory;
        ::setenv("XDG_STATE_HOME", path.c_str(), 1);
    }
    static void remove(const std::string &path)
    {
        struct stat st
        {
        };
        if( ::lstat(path.c_str(), &st) != 0 ) {
            return;
        }
        if( !S_ISDIR(st.st_mode) ) {
            ::unlink(path.c_str());
            return;
        }
        DIR *directory = ::opendir(path.c_str());
        if( !directory ) {
            return;
        }
        while( auto *entry = ::readdir(directory) ) {
            const std::string name = entry->d_name;
            if( name != "." && name != ".." ) {
                remove(path + "/" + name);
            }
        }
        ::closedir(directory);
        ::rmdir(path.c_str());
    }
    ~Temporary()
    {
        remove(path);
    }
    std::string file(const std::string &name) const
    {
        return path + "/" + name;
    }
    void write(const std::string &name, const Bytes &bytes)
    {
        std::ofstream out(file(name), std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        CHECK(bool(out));
    }
};

template <class F> int run(F test)
{
    try {
        test();
        std::cout << "Passed\n";
        return 0;
    } catch( const std::exception &error ) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
