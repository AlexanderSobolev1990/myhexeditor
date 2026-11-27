# myHexEditor

Двоичный редактор для Astra Linux 1.8: C++14, общее ядро без Qt,
графический интерфейс Qt 5, CLI и TUI. Версия задаётся в `cmake/Version.cmake`.

Версия 0.0.1 содержит три самостоятельных интерфейса одного редактора.
Ядро не загружает файл целиком: исходные диапазоны читаются позиционно,
изменённые байты хранятся на диске. Графическое окно рисует видимые строки.

| Интерфейс | Программа | Возможности |
| --- | --- | --- |
| GUI | `myHexEditor` / установленная команда `myhexeditor` | Вкладки, HEX и текст, Undo/Redo, поиск и замена, сравнение, TAG, анализ |
| CLI | `myhexeditor-cli` | Потоковые команды для сценариев и SSH, NDJSON, явное разрешение изменения исходника |
| TUI | `myhexeditor-tui` | Интерактивное редактирование в терминале, навигация, поиск, выделение, анализ, Undo/Redo |

Поддерживаются вставка, удаление, заполнение шаблоном, экспорт диапазона,
точный и маскированный HEX-поиск, ASCII case folding, сравнение, CRC32 и
OpenSSL-хеши, целочисленный/вещественный интерпретатор, UnixTime 32/64 в UTC, x86 16/32/64 через
Capstone, XOR-экспорт. GUI импортирует XML TAG wxHexEditor и применяет TAG как
шаблон относительно курсора. Блочные устройства открываются для чтения.

## Сборка

```bash
./install_build_req.sh
./build.sh --type Release --test --package
```

Нужны GCC с C++14, CMake ≥ 3.20, OpenSSL, Capstone, заголовки Boost;
для TUI — ncursesw, для GUI — Qt ≥ 5.15. Тесты используют Python 3 и Qt Test.
`install_build_req.sh` устанавливает пакеты из репозиториев системы.

Для сервера без Qt:

```bash
./install_build_req.sh --headless
./build.sh --type Release --headless --test --package
```

`bin/<тип сборки>` содержит приложения, подкаталог `tests` — проверки.
DEB находятся в `deb`. Настройки CMake сохраняются в каталоге сборки;
вернуть интерфейс после `--headless` можно через `-DMYHEXEDITOR_BUILD_GUI=ON`.
`--cli-only` отключает GUI и TUI. `--j N` задаёт число параллельных задач,
`--tests OFF` отключает сборку тестов. `rebuild.sh` очищает только `build` и
`bin` перед сборкой; ранее созданные DEB сохраняются в `deb`.

```text
bin/Release/
├── myHexEditor
├── myhexeditor-cli
├── myhexeditor-tui
└── tests/{test_core,test_io,test_analysis,test_large_files,test_gui}
deb/
├── myhexeditor_v0.0.1.deb
├── myhexeditor-cli_v0.0.1.deb
└── myhexeditor-tui_v0.0.1.deb
```

Имена DEB формирует CMake из `cmake/Version.cmake`; номер версии нужно менять
только там. Пакеты создаются в Release. Каталоги `build`, `bin`, `deb` не
включаются в Git.

## Установка

```bash
sudo apt install ./deb/myhexeditor_v0.0.1.deb
sudo apt install ./deb/myhexeditor-cli_v0.0.1.deb
sudo apt install ./deb/myhexeditor-tui_v0.0.1.deb
```

Пакеты независимы; Qt требуется только графическому приложению. Программы
устанавливаются в `/opt/myHexEditor/bin`, команды доступны через `/usr/bin`.
APT устанавливает зависимости из настроенных репозиториев Astra Linux.
Удаление: `sudo apt purge myhexeditor myhexeditor-cli myhexeditor-tui`.
Пользовательские настройки и аварийные сессии удалением пакетов не затрагиваются.

## Использование

```bash
bin/Release/myHexEditor firmware.bin
bin/Release/myhexeditor-tui firmware.bin
bin/Release/myhexeditor-cli find firmware.bin --hex 'DE AD ?? EF' --json
bin/Release/myhexeditor-cli hash firmware.bin --algorithm sha256
bin/Release/myhexeditor-cli patch firmware.bin --offset 0x100 --hex 'FF' --output patched.bin
```

В CLI изменение исходника требует `--in-place`; существующий выходной файл —
`--force`. Адреса принимаются в десятичной форме или с префиксом `0x`.
В TUI клавиша F1 открывает справку, Tab переключает HEX/ASCII, F6 сохраняет.
F2 включает Mark с выделением обоих концов диапазона и зелёным курсором;
Ctrl+S открывает слева таблицу интерпретации, Ctrl+T меняет LE/BE, Ctrl+U — знак чисел.
Ctrl+B переключает 8/16/32 байта в строке по кругу, Ctrl+A переключает адреса HEX/DEC,
Ctrl+F ищет ASCII-текст. В TUI файлы открываются только для чтения; F4 разрешает
правку текущего документа. В GUI открытые файлы доступны только
для чтения до включения красного флажка Edit mode; сохранение требует подтверждения.
Tab/Shift+Tab переключают файлы, F6 переключает HEX/текст.
Подробности: [руководство](doc/user_guide.md).

## Большие файлы и сохранение

64-битные смещения проверяются до арифметических операций. Тесты используют
файлы размером >1 ГиБ, 100 ГиБ и 1 ТиБ; для 100 ГиБ и 1 ТиБ проверяются sparse-файлы.
Открытие и локальная правка не требуют RAM пропорционально размеру файла.
Полное хеширование/поиск читают весь выбранный диапазон; их время зависит от
накопителя и объёма данных. Метаданные растут с числом правок и результатов.

Сохранение создаёт временный файл рядом с назначением, выполняет `fsync`,
атомарную замену и `fsync` каталога. Исходник сохраняется отдельной жёсткой
ссылкой для Undo после Save. На диске нужно место для результата и сохраняемой
истории. Отмена или ошибка до замены оставляет прежний файл. Обнаруженное внешнее
изменение блокирует чтение/сохранение. Символические ссылки и чужие жёсткие
ссылки требуют Save As.

Контрольные точки находятся в `$XDG_STATE_HOME/myHexEditor` или
`~/.local/state/myHexEditor`. GUI предлагает восстановление при запуске;
TUI и CLI имеют `--recover` / `recover`. Восстанавливается последнее завершённое
состояние, история Undo предыдущего процесса не восстанавливается.

Границы первой версии и дальнейшие задачи описаны в
[состоянии реализации](doc/development/implementation_status.md).
Проверки и их ограничения — в [doc/testing.md](doc/testing.md),
устройство ядра — в [doc/architecture.md](doc/architecture.md).

## Оформление

Файлы: `snake_case.hpp` / `snake_case.cpp`; классы: `PascalCase`; методы:
`camelCase`; поля: завершающий `_`. Документация Doxygen — на русском.
Форматирование задаёт `.clang-format`, общие текстовые настройки — `.editorconfig`.
Правила Git находятся в `GIT_CONVENTIONS.md`.
Проверка оформления: `tools/validation/check_format.sh` (clang-format 16).
Отдельный `CODE_STYLE.md` не нужен: правила форматирования исполняются инструментом.

Иконка создана встроенным image_gen; оригинал и запрос сохранены в
`resources/icons/source`. Цвет надписи `hex` и рамки соответствует обычному
зелёному Fly/Linux terminal (`#18B218`). `tools/icons/resize.py` воспроизводимо
создаёт установочные PNG 16–512 пикселей; для него нужен Pillow.

## Происхождение

Новая реализация использует wxHexEditor как функциональный ориентир и поддерживает
его XML TAG. Исходный код wxHexEditor и его графические ресурсы не копировались.
Структура сборки и оформление ориентированы на соседний tpcsolution_114.
Лицензия нового кода: GPL-3.0-or-later, полный текст в `LICENSE`.
