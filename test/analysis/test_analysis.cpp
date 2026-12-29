#include "support.hpp"

#include <algorithm>
#include <ctime>
#include <random>

int main()
{
    return run([] {
        Temporary temporary;
        Document unchanged;
        unchanged.replace(0, 0, {0x41, 0x42});
        const auto unchangedSnapshot = unchanged.snapshot();
        const auto noMatches = replaceMatches(unchangedSnapshot, parseSearchHex("FF"), {0}, 0, unchanged.size());
        CHECK(noMatches.count == 0 && noMatches.snapshot.sameIdentity(unchangedSnapshot));
        Document document;
        document.replace(0, 0, {'1', '2', '3', '4', '5', '6', '7', '8', '9'});
        CHECK(checksum(document.snapshot(), "crc32", 0, 9) == "cbf43926");
        CHECK(checksum(document.snapshot(), "sha256", 0, 9) ==
              "15e2b0d3c33891ebb0f1ef609ec419420c20e320ce94c65fbc8c3312448eb225");
        expectError([] { parseOffset("-1"); });
        expectError([] { parseOffset("123x"); });
        expectError([] { parseHex("ABC"); });
        CHECK(parseOffset("012") == 12);
        CHECK(parseHex("01 aB ff") == Bytes({1, 0xab, 0xff}));
        CHECK(xorView(document.snapshot(), {0xff}).read(0, 1) == Bytes({0xce}));
        CHECK(interpret({0xff, 0xff}, false).find("int16: -1") != std::string::npos);
        CHECK(interpretValues({}, false).empty());
        CHECK(interpret({0xff, 0x7f}, false) == "uint8: 255\nint8: -1\nuint16: 32767\nint16: 32767\n");
        const auto interpretedValue = [](const Bytes &bytes, bool big, ValueType type) {
            const auto values = interpretValues(bytes, big);
            const auto entry = std::find_if(values.begin(), values.end(),
                                            [&](const InterpretedValue &value) { return value.type == type; });
            CHECK(entry != values.end());
            return *entry;
        };
        const auto interpreted = [&](const Bytes &bytes, bool big, ValueType type) {
            return interpretedValue(bytes, big, type).value;
        };
        CHECK(interpreted({0x41}, false, ValueType::Binary) == "01000001");
        CHECK(interpreted({0x41}, false, ValueType::Ascii) == "A");
        CHECK(interpreted({0x0a}, false, ValueType::Ascii) == "LF");
        CHECK(interpreted({0x20}, false, ValueType::Ascii) == "SP");
        CHECK(interpreted({0xff}, false, ValueType::Ascii) == "0xFF");
        CHECK(interpreted({0x80, 0x00}, false, ValueType::Int16) == "128");
        CHECK(interpreted({0x80, 0x00}, true, ValueType::Int16) == "-32768");
        CHECK(interpreted(Bytes(8, 0xff), false, ValueType::UInt64) == "18446744073709551615");
        CHECK(interpreted(Bytes(8, 0xff), false, ValueType::Int64) == "-1");
        CHECK(interpreted({0, 0, 0x80, 0x3f}, false, ValueType::Float32) == "1");
        CHECK(interpreted({0x3f, 0x80, 0, 0}, true, ValueType::Float32) == "1");
        CHECK(interpreted({0, 0, 0, 0, 0, 0, 0xf0, 0x3f}, false, ValueType::Float64) == "1");
        CHECK(interpreted({0, 0, 0, 0x80}, false, ValueType::Float32) == "-0");
        CHECK(interpreted({0, 0, 0x80, 0x7f}, false, ValueType::Float32) == "inf");
        CHECK(interpreted({0, 0, 0xc0, 0x7f}, false, ValueType::Float32).find("nan") != std::string::npos);
        CHECK(interpreted(Bytes(4, 0), false, ValueType::UnixTime32) == "1970-01-01 00:00:00 UTC");
        CHECK(interpreted({0x80, 0, 0x92, 0x65}, false, ValueType::UnixTime32) == "2024-01-01 00:00:00 UTC");
        CHECK(interpreted({0x65, 0x92, 0, 0x80}, true, ValueType::UnixTime32) == "2024-01-01 00:00:00 UTC");
        CHECK(interpreted({0xff, 0xff, 0xff, 0x7f}, false, ValueType::UnixTime32) == "2038-01-19 03:14:07 UTC");
        CHECK(interpreted({0, 0, 0, 0x80}, false, ValueType::UnixTime32) == "1901-12-13 20:45:52 UTC");
        CHECK(interpreted({0, 0, 0, 0x80}, false, ValueType::UnixTime32Unsigned) == "2038-01-19 03:14:08 UTC");
        CHECK(interpreted(Bytes(4, 0xff), false, ValueType::UnixTime32) == "1969-12-31 23:59:59 UTC");
        CHECK(interpreted(Bytes(4, 0xff), false, ValueType::UnixTime32Unsigned) == "2106-02-07 06:28:15 UTC");
        CHECK(interpreted({0, 0, 0, 0, 1, 0, 0, 0}, false, ValueType::UnixTime64) == "2106-02-07 06:28:16 UTC");
        CHECK(interpreted({0x7f, 0x41, 0xf4, 0xff, 0x3a, 0, 0, 0}, false, ValueType::UnixTime64) ==
              "9999-12-31 23:59:59 UTC");
        CHECK(interpreted({0, 9, 0x6e, 0x88, 0xf1, 0xff, 0xff, 0xff}, false, ValueType::UnixTime64) ==
              "0001-01-01 00:00:00 UTC");
        CHECK(!interpretedValue({0x80, 0x41, 0xf4, 0xff, 0x3a, 0, 0, 0}, false, ValueType::UnixTime64).valid);
        CHECK(!interpretedValue({0xff, 8, 0x6e, 0x88, 0xf1, 0xff, 0xff, 0xff}, false, ValueType::UnixTime64).valid);
        CHECK(!interpretedValue(Bytes(8, 0xff), false, ValueType::UnixTime64Unsigned).valid);
        CHECK(!interpretedValue({0, 0, 0, 0, 0, 0, 0, 0x80}, false, ValueType::UnixTime64).valid);
        CHECK(interpret(Bytes(4, 0), false) ==
              "uint8: 0\nint8: 0\nuint16: 0\nint16: 0\nuint32: 0\nint32: 0\nfloat: 0\n");
        const auto *oldTimezone = std::getenv("TZ");
        const bool hadTimezone = oldTimezone != nullptr;
        const std::string savedTimezone = oldTimezone ? oldTimezone : "";
        for( const auto *zone : {"UTC0", "MSK-3", "EST5EDT"} ) {
            CHECK(::setenv("TZ", zone, 1) == 0);
            ::tzset();
            CHECK(interpreted({0x80, 0, 0x92, 0x65}, false, ValueType::UnixTime32) == "2024-01-01 00:00:00 UTC");
        }
        if( hadTimezone ) {
            ::setenv("TZ", savedTimezone.c_str(), 1);
        } else {
            ::unsetenv("TZ");
        }
        ::tzset();
        CHECK(disassemble({0x90, 0xc3}, 0x1000, 64).find("ret") != std::string::npos);
        document.fill(0, document.size(), 2 * 1024 * 1024 + 30, {0});
        document.replace(1024 * 1024 - 1, 4, {0xab, 0xcd, 0xab, 0xcd});
        std::vector<Offset> matches;
        find(document.snapshot(), parseSearchHex("AB CD"), 0, document.size(), [&](Offset offset) {
            matches.push_back(offset);
            return true;
        });
        CHECK(matches == std::vector<Offset>({1024 * 1024 - 1, 1024 * 1024 + 1}));
        std::vector<Offset> reversed;
        find(
            document.snapshot(), parseSearchHex("A? ?D"), 0, document.size(),
            [&](Offset offset) {
                reversed.push_back(offset);
                return true;
            },
            {}, true);
        CHECK(reversed == std::vector<Offset>({1024 * 1024 + 1, 1024 * 1024 - 1}));
        const auto before = document.snapshot();
        document.replace(document.size() - 1, 1, {0xff, 0xee});
        std::vector<Difference> differences;
        compare(before, document.snapshot(), [&](Difference difference) {
            differences.push_back(difference);
            return true;
        });
        CHECK(differences.size() == 1 && differences[0].offset == before.size() - 1 && differences[0].length == 2);
        exportTags(temporary.file("tags.xml"), "sample", {{0, 1, "a<&\"", "#123456"}, {5, 9, "range", "#abcdef"}});
        const auto tags = importTags(temporary.file("tags.xml"), 10);
        CHECK(tags.size() == 2 && tags[0].text == "a<&\"" && tags[1].end == 9);
        expectError([&] { importTags(temporary.file("tags.xml"), 8); });
        std::string nested;
        for( int i = 0; i < 33; ++i ) {
            nested += "<x>";
        }
        for( int i = 0; i < 33; ++i ) {
            nested += "</x>";
        }
        temporary.write("deep.xml", Bytes(nested.begin(), nested.end()));
        expectError([&] { importTags(temporary.file("deep.xml"), 10); });
        const std::string dtd = "<!DOCTYPE x [<!ENTITY a 'test'>]><x/>";
        temporary.write("dtd.xml", Bytes(dtd.begin(), dtd.end()));
        expectError([&] { importTags(temporary.file("dtd.xml"), 10); });
        const std::string broken = "<wxHexEditor_XML_TAG></wrong>";
        temporary.write("broken.xml", Bytes(broken.begin(), broken.end()));
        expectError([&] { importTags(temporary.file("broken.xml"), 10); });
        exportTags(temporary.file("spaces.xml"), "sample", {{0, 1, "  spaced text  ", "#123456"}});
        CHECK(importTags(temporary.file("spaces.xml"), 10).at(0).text == "  spaced text  ");

        // Сравнить поиск и неперекрывающуюся замену с простым независимым эталоном.
        std::mt19937 random(0x41bea);
        for( unsigned trial = 0; trial < 1500; ++trial ) {
            Bytes data(random() % 200), replacement(random() % 6);
            for( auto &byte : data ) {
                byte = static_cast<std::uint8_t>('A' + random() % 4);
            }
            for( auto &byte : replacement ) {
                byte = static_cast<std::uint8_t>(random() % 256);
            }
            Search search;
            search.caseInsensitive = trial % 3 == 0;
            search.bytes.resize(1 + random() % 8);
            if( trial % 2 ) {
                search.mask.resize(search.bytes.size(), 0xff);
                search.mask[0] = 0;
            }
            for( auto &byte : search.bytes ) {
                byte = static_cast<std::uint8_t>('A' + random() % 4 + (search.caseInsensitive ? 32 : 0));
            }
            const Offset begin = random() % (data.size() + 1);
            const Offset length = random() % (data.size() - begin + 1);
            std::vector<Offset> expected;
            for( Offset at = begin; at + search.bytes.size() <= begin + length; ++at ) {
                bool equal = true;
                for( std::size_t i = 0; i < search.bytes.size(); ++i ) {
                    auto a = data[static_cast<std::size_t>(at) + i], b = search.bytes[i];
                    if( search.caseInsensitive ) {
                        if( a >= 'A' && a <= 'Z' ) {
                            a = static_cast<std::uint8_t>(a + 32);
                        }
                        if( b >= 'A' && b <= 'Z' ) {
                            b = static_cast<std::uint8_t>(b + 32);
                        }
                    }
                    const auto mask = search.mask.empty() ? 0xff : search.mask[i];
                    equal = equal && (a & mask) == (b & mask);
                }
                if( equal ) {
                    expected.push_back(at);
                }
            }
            Document sample;
            sample.replace(0, 0, data);
            std::vector<Offset> actual;
            find(sample.snapshot(), search, begin, length, [&](Offset at) {
                actual.push_back(at);
                return true;
            });
            CHECK(actual == expected);
            actual.clear();
            find(
                sample.snapshot(), search, begin, length,
                [&](Offset at) {
                    actual.push_back(at);
                    return true;
                },
                {}, true);
            std::reverse(expected.begin(), expected.end());
            CHECK(actual == expected);
            std::reverse(expected.begin(), expected.end());
            Bytes edited;
            Offset from = 0, count = 0;
            for( auto at : expected ) {
                if( at < from ) {
                    continue;
                }
                edited.insert(edited.end(), data.begin() + static_cast<std::ptrdiff_t>(from),
                              data.begin() + static_cast<std::ptrdiff_t>(at));
                edited.insert(edited.end(), replacement.begin(), replacement.end());
                from = at + search.bytes.size();
                ++count;
            }
            edited.insert(edited.end(), data.begin() + static_cast<std::ptrdiff_t>(from), data.end());
            const auto replaced = replaceMatches(sample.snapshot(), search, replacement, begin, length);
            CHECK(replaced.count == count);
            CHECK(replaced.snapshot.read(0, static_cast<std::size_t>(replaced.snapshot.size())) == edited);
        }
        std::atomic<bool> stop(true);
        Task cancelled;
        cancelled.cancel = &stop;
        expectError([&] { checksum(document.snapshot(), "sha256", 0, document.size(), cancelled); });
    });
}
