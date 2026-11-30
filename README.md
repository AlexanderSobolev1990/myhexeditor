<img src="resources/icons/hicolor/128x128/apps/myhexeditor.png" width="96" height="96" alt="myhexeditor">

# myhexeditor

## 1. Обзор / Overview

Двоичный редактор для Linux с общим ядром на C++14. Проверен на Astra Linux 1.8 x86-64. /
A binary editor for Linux with a shared C++14 core. Tested on Astra Linux 1.8 x86-64.

| Интерфейс / Interface | Программа / Executable |
| --- | --- |
| GUI (Qt 5) | `myhexeditor` |
| TUI (ncurses) | `myhexeditor-tui` |
| CLI | `myhexeditor-cli` |

Редактирование HEX и текста, вставка/перезапись, Undo/Redo, поиск и сравнение,
хеши, интерпретатор чисел и UnixTime в UTC, дизассемблер x86.
GUI также поддерживает замену и TAG wxHexEditor. Набор возможностей зависит от интерфейса. /
HEX and text editing, insert/overwrite, undo/redo, search and comparison,
hashes, numeric and UTC UnixTime interpretation, and x86 disassembly.
The GUI also supports replacement and wxHexEditor TAG files. Features vary by interface.

Файлы читаются частями. Проверены разреженные (sparse) файлы до 1 ТиБ и полностью
записанный файл больше 1 ГиБ. Сохранение требует места на диске для результата и истории. /
Files are read in chunks. Tests cover sparse files up to 1 TiB and a fully written
file larger than 1 GiB. Saving requires disk space for the result and retained history.

## 2. Скриншоты / Screenshots

GUI — поиск и интерпретация выделенных байтов. / GUI — search and interpretation of selected bytes.

![GUI myhexeditor](doc/screenshots/gui.png)

TUI — выделение и интерпретатор в терминале. / TUI — selection and interpreter in the terminal.

![TUI myhexeditor](doc/screenshots/tui.png)

## 3. Сборка / Build

```bash
./install_build_req.sh
./build.sh --type Release --test --package
```

Скрипт устанавливает зависимости сборки через APT. Нужны компилятор C++14,
CMake ≥ 3.20, Qt ≥ 5.15, ncursesw, OpenSSL, Capstone и Boost; для тестов — Python 3 и Qt Test. /
The dependency script uses APT. Building requires a C++14 compiler, CMake ≥ 3.20,
Qt ≥ 5.15, ncursesw, OpenSSL, Capstone and Boost; tests use Python 3 and Qt Test.

CLI/TUI не требуют Qt: для их отдельной сборки добавьте `--headless` к обеим командам. /
CLI/TUI have no Qt dependency: add `--headless` to both commands to build them separately.

## 4. Результаты сборки / Build output

```text
bin/Release/
├── myhexeditor
├── myhexeditor-cli
├── myhexeditor-tui
└── tests/{test_core,test_io,test_analysis,test_large_files,test_gui}
deb/
├── myhexeditor_v0.0.1.deb
├── myhexeditor-cli_v0.0.1.deb
└── myhexeditor-tui_v0.0.1.deb
```

Версия и имена DEB задаются в [cmake/Version.cmake](cmake/Version.cmake). /
The version and DEB filenames are defined in [cmake/Version.cmake](cmake/Version.cmake).

## 5. Установка и запуск / Install and run

```bash
sudo apt install ./deb/myhexeditor_v0.0.1.deb \
  ./deb/myhexeditor-tui_v0.0.1.deb ./deb/myhexeditor-cli_v0.0.1.deb

myhexeditor file.bin
myhexeditor-tui file.bin
myhexeditor-cli hash file.bin --algorithm sha256
```

Пакеты независимы; APT устанавливает их зависимости. Программы размещаются в
`/opt/myhexeditor/bin`, команды доступны через `/usr/bin`. /
Packages are independent; APT installs their dependencies. Executables are installed
in `/opt/myhexeditor/bin`, with commands available through `/usr/bin`.

GUI/TUI открывают файлы только для чтения: правка включается через **Edit mode** / **F4**.
CLI изменяет исходник только с `--in-place`. /
GUI/TUI open files read-only: enable editing with **Edit mode** / **F4**.
The CLI changes the source file only with `--in-place`.

## 6. Документация / Documentation

- [Руководство / User guide (RU)](doc/user_guide.md)
- [Лицензия / License: GPL-3.0-or-later](LICENSE)
