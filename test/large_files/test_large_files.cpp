#include "support.hpp"

#include <sys/resource.h>

int main()
{
    return run([] {
        Temporary temporary;
        const struct rlimit memory
        {
            256ULL * 1024 * 1024, 256ULL * 1024 * 1024
        };
#if !defined(__SANITIZE_ADDRESS__)
        CHECK(::setrlimit(RLIMIT_AS, &memory) == 0);
#else
        (void) memory;
#endif
        for( Offset length :
             {1024ULL * 1024 * 1024 + 173, 100ULL * 1024 * 1024 * 1024, 1024ULL * 1024 * 1024 * 1024} ) {
            const auto path = temporary.file("large");
            const int fd = ::open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0600);
            CHECK(fd >= 0);
            CHECK(::ftruncate(fd, static_cast<off_t>(length)) == 0);
            const std::uint8_t marker = 0xa5;
            CHECK(::pwrite(fd, &marker, 1, static_cast<off_t>(length - 1)) == 1);
            ::close(fd);
            Document document(path);
            CHECK(document.size() == length);
            CHECK(document.snapshot().read(length - 1, 1) == Bytes({marker}));
            document.replace(length - 1, 1, {0x11, 0x22});
            document.fill(1, 0, 100000000000ULL, {0});
            document.undo();
            CHECK(document.size() == length + 1);
            const auto output = temporary.file("saved");
            document.save(output);
            CHECK(document.snapshot().read(length - 1, 2) == Bytes({0x11, 0x22}));
            struct stat st
            {
            };
            CHECK(::stat(output.c_str(), &st) == 0);
            CHECK(static_cast<Offset>(st.st_size) == length + 1);
            CHECK(static_cast<Offset>(st.st_blocks) * 512 < 16 * 1024 * 1024);
            document.undo();
            CHECK(document.snapshot().read(length - 1, 1) == Bytes({marker}));
            ::unlink(output.c_str());
        }
        struct rusage usage
        {
        };
        ::getrusage(RUSAGE_SELF, &usage);
        std::cout << "Peak RSS: " << usage.ru_maxrss << " KiB\n";
    });
}
