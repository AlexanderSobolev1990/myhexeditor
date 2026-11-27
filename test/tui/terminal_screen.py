"""Small VT screen reader for assertions against the real ncurses output."""
import codecs
import re


class TerminalScreen:
    def __init__(self, rows, columns):
        self.decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
        self.pending = ""
        self.acs = False
        self.saved = (0, 0)
        self.last = " "
        self.resize(rows, columns)

    def resize(self, rows, columns):
        self.rows, self.columns = rows, columns
        self.cells = [[" "] * columns for _ in range(rows)]
        self.x = self.y = 0

    def line(self, row):
        return "".join(self.cells[row])

    def put(self, value):
        if self.x >= self.columns:
            self.x = 0
            self.y = min(self.rows - 1, self.y + 1)
        self.cells[self.y][self.x] = value
        self.last = value
        self.x += 1

    def csi(self, arguments, command):
        if arguments.startswith(("?", ">", "<", "=")):
            return
        values = [int(value or "0") for value in arguments.split(";")]
        amount = values[0] or 1
        if command in ("H", "f"):
            self.y = min(self.rows - 1, amount - 1)
            self.x = min(self.columns - 1, (values[1] or 1) - 1 if len(values) > 1 else 0)
        elif command == "d":
            self.y = min(self.rows - 1, amount - 1)
        elif command in ("G", "`"):
            self.x = min(self.columns - 1, amount - 1)
        elif command in ("A", "B", "C", "D"):
            dx, dy = {"A": (0, -amount), "B": (0, amount), "C": (amount, 0), "D": (-amount, 0)}[command]
            self.y = max(0, min(self.rows - 1, self.y + dy))
            self.x = max(0, min(self.columns - 1, self.x + dx))
        elif command == "J":
            if values[0] in (2, 3):
                self.cells = [[" "] * self.columns for _ in range(self.rows)]
            elif values[0] == 0:
                self.cells[self.y][self.x:] = [" "] * (self.columns - self.x)
                for row in range(self.y + 1, self.rows):
                    self.cells[row] = [" "] * self.columns
        elif command == "K":
            begin = 0 if values[0] in (1, 2) else self.x
            end = min(self.columns, self.x + 1) if values[0] == 1 else self.columns
            self.cells[self.y][begin:end] = [" "] * (end - begin)
        elif command == "X":
            end = min(self.columns, self.x + amount)
            self.cells[self.y][self.x:end] = [" "] * (end - self.x)
        elif command == "P":
            row = self.cells[self.y]
            row[self.x:] = (row[self.x + amount:] + [" "] * amount)[:self.columns - self.x]
        elif command == "@":
            row = self.cells[self.y]
            row[self.x:] = ([" "] * amount + row[self.x:])[:self.columns - self.x]
        elif command == "b":
            for _ in range(amount):
                self.put(self.last)

    def feed(self, data):
        content = self.pending + self.decoder.decode(data)
        i = 0
        while i < len(content):
            value = content[i]
            if value == "\x1b":
                if i + 1 >= len(content):
                    break
                if content[i + 1] == "[":
                    match = re.match(r"\x1b\[([0-?]*)([ -/]*)([@-~])", content[i:])
                    if not match:
                        break
                    self.csi(match[1], match[3])
                    i += len(match[0])
                elif content[i + 1] in "()":
                    if i + 2 >= len(content):
                        break
                    if content[i + 1] == "(":
                        self.acs = content[i + 2] == "0"
                    i += 3
                else:
                    if content[i + 1] == "7":
                        self.saved = (self.x, self.y)
                    elif content[i + 1] == "8":
                        self.x, self.y = self.saved
                    i += 2
                continue
            if value == "\r":
                self.x = 0
            elif value in "\n\v\f":
                self.y = min(self.rows - 1, self.y + 1)
            elif value == "\b":
                self.x = max(0, self.x - 1)
            elif value == "\t":
                self.x = min(self.columns - 1, (self.x // 8 + 1) * 8)
            elif ord(value) >= 32:
                self.put({"q": "─", "x": "│"}.get(value, value) if self.acs else value)
            i += 1
        self.pending = content[i:]
