//----------------------------------------------------------------------------------------------------------------------
/// \file main.cpp
/// \brief Терминальный интерфейс: 64-битные адреса, редактирование и анализ без Qt

#include "analysis/analysis.hpp"

#include <algorithm>
#include <clocale>
#include <csignal>
#include <curses.h>
#include <iostream>
#include <sstream>
#include <unistd.h>

using namespace myhexeditor;

namespace
{
constexpr int NextDocumentKey = KEY_F(35);     // Ctrl+F11
constexpr int PreviousDocumentKey = KEY_F(36); // Ctrl+F12
constexpr int InterpreterWidth = 40;
constexpr int InterpreterGap = 2;
constexpr int InterpreterMinimumRows = 24;
const std::string GeneralShortcuts = "Ctrl+A HEX/DEC | Ctrl+B width | Tab HEX/TXT";
const std::string AnalysisShortcuts = "Ctrl+S Interpr | Search: F3 HEX / Ctrl+F ASCII";
const std::string AllShortcuts = GeneralShortcuts + "  " + AnalysisShortcuts;

volatile std::sig_atomic_t interrupted = 0;
void interrupt(int)
{
    interrupted = 1;
}

struct Terminal
{
    Terminal()
    {
        if( !::isatty(0) || !::isatty(1) ) {
            throw Error("TUI requires an interactive terminal");
        }
        std::setlocale(LC_ALL, "");
        if( !initscr() ) {
            throw Error("Cannot initialize terminal");
        }
        raw();
        noecho();
        keypad(stdscr, true);
        define_key("\033[23;5~", NextDocumentKey);
        define_key("\033[24;5~", PreviousDocumentKey);
        timeout(200);
        curs_set(0);
        if( has_colors() ) {
            start_color();
            use_default_colors();
            init_pair(1, COLOR_GREEN, -1);
            init_pair(2, COLOR_BLACK, COLOR_GREEN);
            init_pair(3, COLOR_RED, -1);
            init_pair(4, COLOR_BLACK, COLORS >= 256 ? 250 : COLOR_WHITE);
        }
        std::signal(SIGINT, interrupt);
        std::signal(SIGTERM, interrupt);
    }
    ~Terminal()
    {
        endwin();
    }
};

struct InputCursor
{
    ~InputCursor()
    {
        curs_set(0);
    }
};

class Editor
{
public:
    struct OpenDocument
    {
        std::unique_ptr<Document> document;
        bool readOnly = true;
    };
    std::vector<OpenDocument> documents;
    std::size_t current = 0;
    void open(std::unique_ptr<Document> document)
    {
        documents.push_back({std::move(document), true});
    }
    Document &doc()
    {
        return *documents[current].document;
    }
    const Document &doc() const
    {
        return *documents[current].document;
    }
    bool readOnly() const
    {
        return documents[current].readOnly;
    }
    Offset cursor = 0, top = 0, anchor = 0;
    bool marking = false, text = false, insert = false, decimalAddresses = false;
    bool interpreter = false, bigEndian = false, unsignedValues = false;
    int pending = -1;
    int requestedColumns = 16;
    std::string message;
    Search search;
    std::vector<Offset> differences;
    std::size_t differenceIndex = 0;

    int addressWidth() const
    {
        return decimalAddresses ? std::max(16, static_cast<int>(std::to_string(doc().size()).size())) : 16;
    }

    int interpreterSpace() const
    {
        return interpreter && COLS >= InterpreterWidth + InterpreterGap + 58 && LINES >= InterpreterMinimumRows
                   ? InterpreterWidth + InterpreterGap
                   : 0;
    }

    Offset columnsPerRow() const
    {
        const int width = COLS - interpreterSpace();
        const int available = width >= addressWidth() + 132 ? 32 : width >= addressWidth() + 68 ? 16 : 8;
        return static_cast<Offset>(std::min(requestedColumns, available));
    }

    unsigned cursorPercent() const
    {
        if( !doc().size() ) {
            return 0;
        }
        if( cursor >= doc().size() ) {
            return 100;
        }
        return std::min(99U, static_cast<unsigned>(static_cast<long double>(cursor) * 100 / doc().size()));
    }

    struct ViewLayout
    {
        int width, rows, hintRow, hintRows, statusRow, tableX;
        bool valid;
    };
    ViewLayout layout() const
    {
        const int tableX = interpreterSpace();
        const int width =
            std::max(0, std::min(COLS - 1, tableX + addressWidth() + static_cast<int>(columnsPerRow()) * 4 + 3));
        const int hintRows = width >= static_cast<int>(AllShortcuts.size()) ? 1 : 2;
        return {width,
                std::max(1, LINES - 9 - hintRows),
                std::max(0, LINES - 4 - hintRows),
                hintRows,
                std::max(0, LINES - 4),
                tableX,
                COLS >= 58 && LINES >= 10 + hintRows};
    }

    void writeLine(int row, const std::string &value)
    {
        const auto view = layout();
        if( view.valid ) {
            move(row, 0);
            clrtoeol();
            addnstr(value.c_str(), view.width);
        }
    }

    void writeStatus(const std::string &value)
    {
        writeLine(layout().statusRow, value);
    }

    void keyTable(int y, const std::vector<std::string> &cells, int width)
    {
        const int count = static_cast<int>(cells.size());
        for( std::size_t i = 0; i < cells.size(); ++i ) {
            const int x = static_cast<int>(i) * (width - 1) / count;
            const int next = static_cast<int>(i + 1) * (width - 1) / count;
            mvaddch(y, x, '|');
            mvaddnstr(y, x + 1, cells[i].c_str(), next - x - 1);
        }
        mvaddch(y, width - 1, '|');
    }

    std::pair<Offset, Offset> range() const
    {
        if( marking ) {
            const auto first = std::min(anchor, cursor);
            const auto last = std::max(anchor, cursor);
            return {first, last - first + (last < doc().size() ? 1 : 0)};
        }
        return {cursor, cursor < doc().size() ? 1 : 0};
    }

    void drawInterpreter(const Snapshot &state)
    {
        const auto selected = range();
        const auto start = marking ? selected.first : cursor;
        const auto length = std::min<Offset>(8, marking ? selected.second : state.size() - start);
        const auto values = interpretValues(state.read(start, static_cast<std::size_t>(length)), bigEndian);
        const ValueType types[] = {ValueType::Binary,
                                   ValueType::Ascii,
                                   unsignedValues ? ValueType::UInt8 : ValueType::Int8,
                                   unsignedValues ? ValueType::UInt16 : ValueType::Int16,
                                   unsignedValues ? ValueType::UInt32 : ValueType::Int32,
                                   unsignedValues ? ValueType::UInt64 : ValueType::Int64,
                                   ValueType::Float32,
                                   ValueType::Float64,
                                   unsignedValues ? ValueType::UnixTime32Unsigned : ValueType::UnixTime32,
                                   unsignedValues ? ValueType::UnixTime64Unsigned : ValueType::UnixTime64};
        const char *labels[] = {"Binary", "ASCII",      "8 bit",       "16 bit",      "32 bit",
                                "64 bit", "Float (32)", "Double (64)", "UnixTime 32", "UnixTime 64"};
        attron(COLOR_PAIR(1) | A_BOLD);
        const auto title =
            std::string("Interpreter ") + (bigEndian ? "BE" : "LE") + (unsignedValues ? " unsigned" : " signed");
        mvaddnstr(2, 0, title.c_str(), InterpreterWidth);
        attroff(COLOR_PAIR(1) | A_BOLD);
        for( int row : {3, 15} ) {
            mvhline(row, 1, ACS_HLINE, InterpreterWidth - 2);
            mvaddch(row, 0, row == 3 ? ACS_ULCORNER : ACS_LLCORNER);
            mvaddch(row, 13, row == 3 ? ACS_TTEE : ACS_BTEE);
            mvaddch(row, InterpreterWidth - 1, row == 3 ? ACS_URCORNER : ACS_LRCORNER);
        }
        for( int row = 4; row < 15; ++row ) {
            for( int x : {0, 13, InterpreterWidth - 1} ) {
                mvaddch(row, x, ACS_VLINE);
            }
        }
        mvaddstr(4, 1, "Type");
        mvaddstr(4, 14, "Value");
        for( std::size_t row = 0; row < 10; ++row ) {
            const auto found = std::find_if(values.begin(), values.end(),
                                            [&](const InterpretedValue &value) { return value.type == types[row]; });
            const auto value = found == values.end() ? "--" : found->valid ? found->value : "Out of range";
            mvaddnstr(static_cast<int>(row) + 5, 1, labels[row], 12);
            if( found != values.end() && !found->valid ) {
                attron(COLOR_PAIR(3));
            }
            mvaddnstr(static_cast<int>(row) + 5, 14, value.c_str(), InterpreterWidth - 15);
            attroff(COLOR_PAIR(3));
        }
        std::ostringstream context;
        context << "At 0x" << std::hex << std::uppercase << start << std::dec << " | " << length << " bytes";
        mvaddnstr(16, 0, context.str().c_str(), InterpreterWidth);
        mvaddnstr(17, 0, "Ctrl+T LE/BE | Ctrl+U signed/unsigned", InterpreterWidth);
    }
    std::string prompt(const std::string &label, std::string value = {})
    {
        InputCursor inputCursor;
        for( ;; ) {
            draw();
            const auto view = layout();
            if( view.valid ) {
                const auto content = label + value;
                const auto capacity = static_cast<std::size_t>(view.width - 1);
                auto begin = content.size() > capacity ? content.size() - capacity : 0;
                // Не начинать видимую часть пути посреди многобайтового символа UTF-8.
                while( begin < content.size() && (static_cast<unsigned char>(content[begin]) & 0xc0) == 0x80 ) {
                    ++begin;
                }
                writeStatus(content.substr(begin));
                curs_set(1);
            } else {
                curs_set(0);
            }
            refresh();
            const int key = getch();
            if( key == ERR || key == KEY_RESIZE ) {
                if( !interrupted ) {
                    continue;
                }
            }
            if( key == 27 || interrupted ) {
                throw Cancelled();
            }
            if( !view.valid ) {
                continue;
            }
            if( key == '\n' || key == '\r' ) {
                break;
            }
            if( key == KEY_BACKSPACE || key == 127 || key == 8 ) {
                if( !value.empty() ) {
                    value.pop_back();
                }
            } else if( key >= 32 && key <= 255 && value.size() < 65536 ) {
                value += static_cast<char>(key);
            }
        }
        return value;
    }
    Task task()
    {
        Task result;
        result.progress = [this](Offset done, Offset total) {
            if( interrupted ) {
                throw Cancelled();
            }
            timeout(0);
            const int key = getch();
            timeout(200);
            if( key == 27 || key == 3 ) {
                throw Cancelled();
            }
            if( key == KEY_RESIZE ) {
                draw();
            }
            writeStatus(
                "Working: " +
                std::to_string(total ? static_cast<unsigned>(static_cast<long double>(done) * 100 / total) : 100U) +
                "%  Esc cancels");
            refresh();
        };
        return result;
    }
    void writable()
    {
        if( readOnly() ) {
            throw Error("Read-only mode; F4 enables editing");
        }
    }
    void changed()
    {
        pending = -1;
        marking = false;
        cursor = std::min(cursor, doc().size());
        doc().checkpoint();
    }
    void save()
    {
        writable();
        const auto path = doc().path().empty() ? prompt("Save as: ") : doc().path();
        doc().save(path, task());
        message = "Saved";
    }
    bool allowClose()
    {
        if( !doc().dirty() ) {
            return true;
        }
        for( ;; ) {
            draw();
            const auto view = layout();
            if( view.valid ) {
                writeStatus("Save changes? (Y)es / (N)o / (C)ancel");
            }
            refresh();
            const int key = getch();
            if( key == 27 || interrupted ) {
                throw Cancelled();
            }
            if( !view.valid ) {
                continue;
            }
            if( key == 'y' || key == 'Y' ) {
                save();
                return true;
            }
            if( key == 'n' || key == 'N' ) {
                return true;
            }
            if( key == 'c' || key == 'C' || key == '\n' || key == '\r' ) {
                message = "Cancelled";
                return false;
            }
        }
    }
    void page(const std::string &content)
    {
        std::vector<std::string> lines;
        std::istringstream input(content);
        std::string line;
        while( std::getline(input, line) ) {
            lines.push_back(line);
        }
        std::size_t start = 0;
        for( ;; ) {
            erase();
            for( int row = 0; row < std::max(1, LINES - 1) && start + static_cast<std::size_t>(row) < lines.size();
                 ++row ) {
                mvaddnstr(row, 0, lines[start + static_cast<std::size_t>(row)].c_str(), std::max(0, COLS - 1));
            }
            mvaddnstr(std::max(0, LINES - 1), 0, "Up/Down scroll | Esc/Enter returns", std::max(0, COLS - 1));
            refresh();
            const int key = getch();
            if( key == 27 || key == '\n' || interrupted ) {
                break;
            }
            if( key == KEY_DOWN && start + 1 < lines.size() ) {
                ++start;
            }
            if( key == KEY_UP && start ) {
                --start;
            }
            if( key == KEY_NPAGE ) {
                start = std::min(lines.empty() ? 0 : lines.size() - 1,
                                 start + static_cast<std::size_t>(std::max(1, LINES - 2)));
            }
            if( key == KEY_PPAGE ) {
                const auto step = static_cast<std::size_t>(std::max(1, LINES - 2));
                start = start > step ? start - step : 0;
            }
        }
    }
    void findNext(bool backward, bool ask, bool ascii = false)
    {
        if( ask ) {
            Search next;
            if( ascii ) {
                const auto value = prompt("Find ASCII (literal text): ");
                for( char byte : value ) {
                    if( static_cast<unsigned char>(byte) > 127 ) {
                        throw Error("ASCII search accepts ASCII text; use F3 for other byte values");
                    }
                }
                next.bytes.assign(value.begin(), value.end());
            } else {
                next = parseSearchHex(prompt("Find HEX (?? wildcard): "));
            }
            if( next.bytes.empty() ) {
                throw Error("Search pattern must not be empty");
            }
            search = std::move(next);
        }
        if( search.bytes.empty() ) {
            throw Error("Set a search pattern with F3 (HEX) or Ctrl+F (ASCII)");
        }
        pending = -1;
        draw();
        refresh();
        bool found = false;
        auto match = [&](Offset offset) {
            cursor = offset;
            found = true;
            return false;
        };
        const auto state = doc().snapshot();
        if( backward ) {
            const auto overlap = static_cast<Offset>(search.bytes.size() - 1);
            const auto end = cursor + std::min(overlap, state.size() - cursor);
            find(
                state, search, 0, end, [&](Offset at) { return at < cursor ? match(at) : true; }, task(), true);
            if( !found ) {
                find(state, search, cursor, doc().size() - cursor, match, task(), true);
            }
        } else {
            const auto start = std::min(cursor + (ask ? 0 : 1), doc().size());
            find(state, search, start, doc().size() - start, match, task());
            if( !found ) {
                const auto end = start + std::min<Offset>(search.bytes.size() - 1, state.size() - start);
                find(
                    state, search, 0, end, [&](Offset at) { return at < start ? match(at) : true; }, task());
            }
        }
        message = found ? "Match found" : "No match";
    }
    void draw()
    {
        erase();
        const auto view = layout();
        if( !view.valid ) {
            const auto warning =
                "Resize terminal to at least 58 columns and " + std::to_string(10 + view.hintRows) + " rows";
            addnstr(warning.c_str(), std::max(0, COLS - 1));
            return;
        }
        const Offset columns = columnsPerRow(), rows = static_cast<Offset>(view.rows);
        cursor = std::min(cursor, doc().size());
        if( cursor < top || cursor - top >= rows * columns ) {
            top = cursor / columns * columns;
        }
        top = top / columns * columns;
        attron(COLOR_PAIR(1) | A_BOLD);
        const auto title = "myhexeditor " MYHEXEDITOR_VERSION " | " +
                           (doc().path().empty() ? "Untitled" : doc().path()) + (doc().dirty() ? " *" : "");
        mvaddnstr(0, 0, title.c_str(), COLS - 1);
        attroff(COLOR_PAIR(1) | A_BOLD);
        if( !readOnly() ) {
            attron(COLOR_PAIR(3) | A_BOLD);
        }
        mvaddstr(1, 0, readOnly() ? "RO" : "RW");
        attroff(COLOR_PAIR(3) | A_BOLD);
        std::ostringstream status;
        status << ' ' << (insert ? "INS" : "OVR") << ' ' << (text ? "TEXT" : "HEX") << " | address "
               << (decimalAddresses ? "DEC " : "HEX 0x");
        if( decimalAddresses ) {
            status << cursor;
        } else {
            status << std::hex << std::uppercase << cursor << std::dec;
        }
        status << " | size " << doc().size() << " | file " << current + 1 << '/' << documents.size()
               << " (Ctrl+F11/12)";
        if( marking ) {
            status << " | Mark " << range().second;
        }
        const auto suffix = " | " + std::to_string(columns) + " bytes/row | " + std::to_string(cursorPercent()) + '%';
        auto statusText = status.str();
        const auto metadataWidth = static_cast<std::size_t>(COLS - 3) - suffix.size();
        if( statusText.size() > metadataWidth ) {
            statusText.resize(metadataWidth - 3);
            statusText += "...";
        }
        statusText += suffix;
        mvaddnstr(1, 2, statusText.c_str(), COLS - 3);
        attron(COLOR_PAIR(1));
        mvaddstr(2, view.tableX, decimalAddresses ? "Offset (DEC)" : "Offset (HEX)");
        const int hexStart = view.tableX + addressWidth() + 2;
        for( Offset column = 0; column < columns; ++column ) {
            mvprintw(2, hexStart + static_cast<int>(column) * 3, "%02X", static_cast<unsigned>(column));
        }
        mvaddstr(2, hexStart + 1 + static_cast<int>(columns) * 3, "ASCII");
        attroff(COLOR_PAIR(1));
        mvhline(3, view.tableX, ACS_HLINE, view.width - view.tableX);
        const auto state = doc().snapshot();
        const auto selected = range();
        for( Offset row = 0; row < rows; ++row ) {
            const auto at = top + row * columns;
            if( at > doc().size() ) {
                break;
            }
            const auto bytes = state.read(at, static_cast<std::size_t>(std::min(columns, doc().size() - at)));
            const int y = static_cast<int>(row) + 4;
            mvprintw(y, view.tableX, decimalAddresses ? "%0*llu " : "%0*llX ", addressWidth(),
                     static_cast<unsigned long long>(at));
            for( Offset column = 0; column < columns; ++column ) {
                const auto pos = at + column;
                if( pos == cursor ) {
                    attron(marking        ? (has_colors() ? COLOR_PAIR(2) : A_REVERSE) | A_UNDERLINE
                           : has_colors() ? COLOR_PAIR(4)
                                          : A_REVERSE);
                } else if( marking && pos >= selected.first && pos - selected.first < selected.second ) {
                    attron(has_colors() ? COLOR_PAIR(2) : A_REVERSE);
                }
                const int x = hexStart + static_cast<int>(column) * 3;
                if( column < bytes.size() ) {
                    const auto byte = bytes[static_cast<std::size_t>(column)];
                    mvprintw(y, x, "%02X", static_cast<unsigned>(byte));
                    mvaddch(y, hexStart + 1 + static_cast<int>(columns * 3 + column),
                            byte >= 32 && byte < 127 ? byte : '.');
                } else if( pos == cursor ) {
                    mvaddstr(y, x, "__");
                }
                attrset(A_NORMAL);
            }
        }
        if( view.tableX ) {
            drawInterpreter(state);
        }
        mvhline(view.hintRow - 1, 0, ACS_HLINE, view.width);
        writeLine(view.hintRow, view.hintRows == 1 ? AllShortcuts : GeneralShortcuts);
        if( view.hintRows == 2 ) {
            writeLine(view.hintRow + 1, AnalysisShortcuts);
        }
        writeStatus(pending >= 0 ? "Type second hex digit; Esc cancels"
                    : interpreter && !view.tableX && message.empty()
                        ? "Interpreter needs 100 columns and 24 rows; Ctrl+S hides"
                        : message);
        mvhline(view.statusRow + 1, 0, ACS_HLINE, view.width);
        keyTable(view.statusRow + 2, {"F1 Help", "F2 Mark", "F3 Find", "F4 RO/RW", "F5 Go"}, view.width);
        keyTable(view.statusRow + 3, {"F6 Save", "F7 Fill", "F8 Delete", "F9 Undo", "F10 Quit"}, view.width);
    }
    bool key(int key)
    {
        const auto columns = columnsPerRow();
        const auto pageSize = columns * static_cast<Offset>(layout().rows);
        if( key == ERR ) {
            return true;
        }
        if( key == KEY_F(10) || key == 17 ) {
            for( std::size_t i = 0; i < documents.size(); ++i ) {
                current = i;
                if( !allowClose() ) {
                    return true;
                }
            }
            return false;
        }
        if( key == 27 ) {
            pending = -1;
            marking = false;
            message.clear();
        } else if( key == KEY_LEFT ) {
            if( cursor ) {
                --cursor;
            }
            pending = -1;
        } else if( key == KEY_RIGHT ) {
            if( cursor < doc().size() ) {
                ++cursor;
            }
            pending = -1;
        } else if( key == KEY_UP ) {
            cursor = cursor >= columns ? cursor - columns : 0;
            pending = -1;
        } else if( key == KEY_DOWN ) {
            cursor += std::min(columns, doc().size() - cursor);
            pending = -1;
        } else if( key == KEY_PPAGE ) {
            cursor = cursor > pageSize ? cursor - pageSize : 0;
            pending = -1;
        } else if( key == KEY_NPAGE ) {
            cursor += std::min(pageSize, doc().size() - cursor);
            pending = -1;
        } else if( key == KEY_HOME ) {
            cursor = 0;
            pending = -1;
        } else if( key == KEY_END ) {
            cursor = doc().size();
            pending = -1;
        } else if( key == '\t' ) {
            text = !text;
            pending = -1;
        } else if( key == KEY_IC ) {
            insert = !insert;
            pending = -1;
        } else if( key == KEY_F(6) ) {
            save();
        } else if( key == KEY_F(4) ) {
            documents[current].readOnly = !readOnly();
            pending = -1;
            message.clear();
        } else if( key == 1 ) {
            decimalAddresses = !decimalAddresses;
            message = decimalAddresses ? "Decimal addresses (DEC)" : "Hexadecimal addresses (HEX)";
        } else if( key == 2 ) {
            requestedColumns = requestedColumns == 32 ? 8 : requestedColumns * 2;
            pending = -1;
        } else if( key == KEY_F(5) ) {
            const auto at = parseOffset(prompt("Address (decimal or 0xHEX): "));
            checkRange(at, 0, doc().size());
            cursor = at;
            pending = -1;
        } else if( key == KEY_F(2) ) {
            marking = !marking;
            anchor = cursor;
            pending = -1;
        } else if( key == KEY_F(9) || key == 26 ) {
            writable();
            doc().undo();
            changed();
        } else if( key == 25 ) {
            writable();
            doc().redo();
            changed();
        } else if( key == KEY_F(3) ) {
            findNext(false, true);
        } else if( key == 6 ) {
            findNext(false, true, true);
        } else if( key == KEY_F(15) ) {
            findNext(true, false);
        } else if( key == 14 ) {
            findNext(false, false);
        } else if( key == KEY_DC || key == KEY_F(8) ) {
            writable();
            const auto selected = range();
            doc().replace(selected.first, selected.second, {});
            cursor = selected.first;
            changed();
        } else if( key == KEY_F(7) ) {
            writable();
            const auto selected = range();
            const auto pattern = parseHex(prompt("Fill HEX: "));
            doc().fill(selected.first, selected.second, selected.second, pattern);
            changed();
        } else if( key == 15 ) {
            const auto path = prompt("Open file: ");
            std::unique_ptr<Document> next(new Document(path));
            open(std::move(next));
            current = documents.size() - 1;
            cursor = top = 0;
            marking = false;
            pending = -1;
            message.clear();
        } else if( key == NextDocumentKey || key == PreviousDocumentKey ) {
            current = (current + (key == NextDocumentKey ? 1 : documents.size() - 1)) % documents.size();
            cursor = top = 0;
            marking = false;
            pending = -1;
            message.clear();
        } else if( key == 12 ) {
            const auto start = parseOffset(prompt("Selection start: "));
            const auto count = parseOffset(prompt("Selection length: "));
            checkRange(start, count, doc().size());
            anchor = start;
            cursor = start + (count ? count - 1 : 0);
            marking = count != 0;
        } else if( key == 5 ) {
            const auto selected = range();
            const auto path = prompt("Export selection to: ");
            struct stat st
            {
            };
            if( ::stat(path.c_str(), &st) == 0 ) {
                throw Error("Export file already exists");
            }
            doc().exportRange(path, selected.first, selected.second, task());
            message = "Export complete";
        } else if( key == 19 || key == 16 ) {
            interpreter = !interpreter;
            pending = -1;
            message.clear();
        } else if( key == 20 && interpreter ) {
            bigEndian = !bigEndian;
        } else if( key == 21 && interpreter ) {
            unsignedValues = !unsignedValues;
        } else if( key == 4 ) {
            page(disassemble(
                doc().snapshot().read(cursor, static_cast<std::size_t>(std::min<Offset>(4096, doc().size() - cursor))),
                cursor, 64));
        } else if( key == 11 ) {
            const auto algorithm = prompt("Hash algorithm: ", "sha256");
            const auto selected = marking ? range() : std::make_pair(Offset(0), doc().size());
            page(algorithm + ": " + checksum(doc().snapshot(), algorithm, selected.first, selected.second, task()));
        } else if( key == 7 ) {
            Snapshot other(std::make_shared<FileSource>(prompt("Compare with: ")));
            differences.clear();
            compare(
                doc().snapshot(), other,
                [&](Difference difference) {
                    differences.push_back(difference.offset);
                    return differences.size() < 10000;
                },
                task());
            differenceIndex = 0;
            if( !differences.empty() ) {
                cursor = std::min(differences[0], doc().size());
            }
            message = std::to_string(differences.size()) + " ranges (limit 10000); ] next difference";
        } else if( key == ']' && !text && !differences.empty() ) {
            differenceIndex = (differenceIndex + 1) % differences.size();
            cursor = std::min(differences[differenceIndex], doc().size());
        } else if( key == KEY_F(1) ) {
            page("myhexeditor TUI " MYHEXEDITOR_VERSION
                 "\n\nArrows / PgUp / PgDn / Home / End: navigate\nF5: address; Ctrl+L: select range; F2: mark\nHEX "
                 "digit pairs edit one byte; Tab switches to ASCII text\nIns: insert/overwrite; F4: "
                 "toggle (files open RO; RW is red)\nCtrl+A: HEX/DEC addresses (byte input is unchanged)\n"
                 "Ctrl+B: cycle row width 8 -> 16 -> 32 -> 8\n"
                 "Narrow windows show fewer bytes until resized\n"
                 "F6: save; F9/Ctrl+Z: undo; Ctrl+Y: redo\nF7: fill; Delete/F8: delete "
                 "selection\nF3: find HEX; Ctrl+F: find literal ASCII (case-sensitive)\n"
                 "Ctrl+N: next; Shift+F3: previous (both search types)\nCtrl+O: open; Ctrl+F11/F12: switch "
                 "documents\nCtrl+E: export selection; Ctrl+S/Ctrl+P: interpreter\n"
                 "Ctrl+T: LE/BE; Ctrl+U: signed/unsigned (interpreter)\n"
                 "Mark includes both endpoints; green cursor\n"
                 "OVR: overwrite; INS: insert (Insert toggles)\nCtrl+D: x86-64 disassembly; Ctrl+K: "
                 "checksum\nCtrl+G: compare; ]: next difference\nEsc cancels prompts and long operations\nF10/Ctrl+Q: "
                 "quit\nRecovery checkpoint follows each completed edit.\n");
        } else if( key == KEY_RESIZE ) {
            top = cursor;
        } else if( key >= 32 && key < 127 ) {
            writable();
            int digit = -1;
            if( key >= '0' && key <= '9' ) {
                digit = key - '0';
            }
            if( key >= 'a' && key <= 'f' ) {
                digit = key - 'a' + 10;
            }
            if( key >= 'A' && key <= 'F' ) {
                digit = key - 'A' + 10;
            }
            if( text || (digit >= 0 && pending >= 0) ) {
                const auto byte = static_cast<std::uint8_t>(text ? key : pending * 16 + digit);
                const auto selected = range();
                const auto at = marking ? selected.first : cursor;
                const Offset removed = marking ? selected.second : (!insert && cursor < doc().size() ? 1 : 0);
                doc().replace(at, removed, {byte});
                cursor = at + 1;
                changed();
            } else if( digit >= 0 ) {
                pending = digit;
            }
        }
        return true;
    }
};
} // namespace

int main(int argc, char **argv)
{
    try {
        if( argc == 2 && std::string(argv[1]) == "--version" ) {
            std::cout << "myhexeditor-tui " MYHEXEDITOR_VERSION "\n";
            return 0;
        }
        if( argc == 2 && std::string(argv[1]) == "--help" ) {
            std::cout << "Usage: myhexeditor-tui [-r] [FILE ...]\n       myhexeditor-tui --recover SESSION\nF1 shows "
                         "keyboard help. Files open read-only; F4 enables editing.\n";
            return 0;
        }
        Editor editor;
        for( int i = 1; i < argc; ++i ) {
            const std::string argument = argv[i];
            if( argument == "-r" || argument == "--read-only" ) {
                continue;
            } else if( argument == "--recover" ) {
                if( ++i >= argc ) {
                    throw Error("Missing recovery session");
                }
                editor.open(Document::recover(argv[i]));
            } else if( argument.compare(0, 2, "--") == 0 ) {
                throw Error("Unknown option: " + argument);
            } else {
                editor.open(std::unique_ptr<Document>(new Document(argument)));
            }
        }
        if( editor.documents.empty() ) {
            editor.open(std::unique_ptr<Document>(new Document));
        }
        Terminal terminal;
        bool running = true;
        while( running && !interrupted ) {
            try {
                editor.draw();
                refresh();
                running = editor.key(getch());
            } catch( const Cancelled & ) {
                editor.message = "Cancelled";
            } catch( const std::exception &error ) {
                editor.message = error.what();
            }
        }
        if( interrupted ) {
            for( auto &document : editor.documents ) {
                document.document->checkpoint();
            }
            endwin();
            ::_exit(130);
        }
        return 0;
    } catch( const std::exception &error ) {
        std::cerr << "myhexeditor-tui: " << error.what() << '\n';
        return 2;
    }
}
