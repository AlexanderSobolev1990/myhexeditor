#include "support.hpp"

#include <random>

int main()
{
    return run([] {
        Temporary temporary;
        Document document;
        CHECK(document.size() == 0 && !document.dirty());
        std::mt19937 generator(0x94175);
        Bytes model;
        std::vector<Bytes> versions(1);
        std::size_t index = 0;
        for( unsigned step = 0; step < 12000; ++step ) {
            const auto action = generator() % 7;
            if( action == 0 && index ) {
                document.undo();
                model = versions[--index];
            } else if( action == 1 && index + 1 < versions.size() ) {
                document.redo();
                model = versions[++index];
            } else {
                const auto offset = generator() % (model.size() + 1);
                const auto removed = generator() % (model.size() - offset + 1);
                Bytes inserted(generator() % 25);
                for( auto &byte : inserted ) {
                    byte = static_cast<std::uint8_t>(generator());
                }
                document.replace(offset, removed, inserted);
                if( !removed && inserted.empty() ) {
                    continue;
                }
                model.erase(model.begin() + static_cast<std::ptrdiff_t>(offset),
                            model.begin() + static_cast<std::ptrdiff_t>(offset + removed));
                model.insert(model.begin() + static_cast<std::ptrdiff_t>(offset), inserted.begin(), inserted.end());
                versions.resize(index + 1);
                versions.push_back(model);
                ++index;
                if( versions.size() > 4096 ) {
                    versions.erase(versions.begin());
                    --index;
                }
            }
            CHECK(document.size() == model.size());
            CHECK(document.snapshot().read(0, model.size()) == model);
        }
        const auto old = document.snapshot();
        document.replace(0, 0, {1, 2, 3});
        CHECK(old.read(0, model.size()) == model);
        expectError([&] { document.replace(document.size() + 1, 0, {1}); });
        expectError([&] { document.replace(0, document.size() + 1, {}); });
        expectError([] { checkedAdd(0, std::numeric_limits<Offset>::max()); });
        document.fill(0, document.size(), 1000000000000ULL, {0x12, 0x34});
        CHECK(document.snapshot().read(999999999998ULL, 2) == Bytes({0x12, 0x34}));
        document.undo();
        CHECK(document.size() == model.size() + 3);
    });
}
