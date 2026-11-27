# Проверки версии 0.0.1

Окружение разработки: Astra Linux SE 1.8.6 x86-64, GCC 12.2, CMake 3.25.1,
Qt 5.15.8, OpenSSL 3.4.0, Capstone 4. Проверки выполнены 27 ноября 2026 года.

## Автоматические проверки

```bash
./build.sh --type Debug --test
./build.sh --type Release --test --package
tools/validation/check_format.sh
lintian --tag-display-limit 0 deb/*.deb
QT_QPA_PLATFORM=xcb xvfb-run -a bin/Release/tests/test_gui
```

Debug и Release: все 7 групп CTest проходят.

| Группа | Что проверяет |
| --- | --- |
| test_core | 12000 случайных правок/Undo/Redo против независимого векторного эталона, снимки, переполнения |
| test_io | Save/Undo после Save, отмена, повтор Save, короткая запись, ссылки, внешние изменения, recovery после аварии и после rename |
| test_analysis | Эталонные CRC/SHA, маски, границы блоков, 1500 случайных поисков/замен, сравнение, интерпретатор, UnixTime UTC при разных TZ, границы дат, x86, XML TAG |
| test_large_files | >1 ГиБ, 100 ГиБ, 1 ТиБ sparse: чтение конца, вставка, Undo, sparse-сохранение |
| test_cli | Настоящий CLI, NDJSON, хеш, поиск, правка, вставка/замена, коды ошибок, необычные имена, ldd без Qt |
| test_tui | Настоящий TUI в PTY: RO и независимый RW документов, Ctrl+F11/Ctrl+F12, цвета, F2 Mark и F6 Save, таблица Ctrl+S, ASCII/HEX-поиск, HEX/DEC, цикл Ctrl+B 8/16/32 без ввода и сообщений; bytes/row и процент 0/25/50/75/99/100%, EOF, пустой файл, адреса 1 ТиБ; координаты линий, меню и постоянных подсказок, длинный ввод и пути, resize при вводе и прогрессе поиска по 2 ГиБ sparse-файлу, PgUp/PgDn, сохранение и проверка файлов, ldd без Qt |
| test_gui | HEX-ввод, RO/Edit mode по вкладкам, Tab/Shift+Tab/F6, кодировка, 1 ТиБ адреса, поиск/Save с подтверждением и отменой, Undo TAG, закрытие; выделение мышью в обе стороны, смена направления, HEX/ASCII, EOF и прокрутка; панели слева, таблица интерпретатора и UnixTime UTC |

Для Mark проверяются зелёный фон HEX/ASCII через SGR, одиночный байт, оба конца
диапазона при движении в обе стороны и смене направления, EOF, точная длина Ctrl+L,
содержимое экспортированных файлов, Fill/Delete/Undo и сохранение F6.
Ctrl+S проверяется на несохранённом RW-документе: исходник не записывается.
В таблице проверяются signed/unsigned, LE/BE, float/double 1.5, UnixTime UTC,
выделение короче восьми байтов, недопустимые даты, EOF и пустой файл.
Дополнительно проверяется возвращение панели после resize по ширине и высоте,
раскладка с панелью при 8/16/32 байтах и ширине 190 колонок для 32 байтов.

Обычный запуск GUI-тестов использует Qt offscreen. Дополнительно тот же набор
проверяется с xcb под Xvfb. Это не заменяет приёмку удобства работы в сеансе Fly.

## Санитайзеры и анализатор

```bash
cmake -S . -B build/ASan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD/bin/ASan" \
  -DMYHEXEDITOR_SANITIZERS=ON -DMYHEXEDITOR_ENABLE_PACKAGING=OFF
cmake --build build/ASan --parallel 2
ctest --test-dir build/ASan --output-on-failure
clang-tidy-16 -p build/Debug src/core/document.cpp src/io/source.cpp \
  src/io/recovery.cpp src/analysis/analysis.cpp --checks='-*,clang-analyzer-*'
```

ASan + UBSan: 7/7 групп проходят. Для GUI LeakSanitizer использует две узкие
сигнатуры `QScreen::QScreen` и `QScroller::grabGesture` в `test/lsan.supp`:
в установленной Qt найдены 464 байта удерживаемых framework-объектов. В ядре,
CLI и TUI подавлений нет. Общая проверка утечек не отключена. Clang Static
Analyzer не выдал диагностик в четырёх файлах ядра/IO/анализа.

## Без Qt

```bash
cmake -S . -B build/Headless -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD/bin/Headless" \
  -DMYHEXEDITOR_BUILD_GUI=OFF -DMYHEXEDITOR_ENABLE_PACKAGING=OFF \
  -DCMAKE_DISABLE_FIND_PACKAGE_Qt5=TRUE
cmake --build build/Headless --parallel 2
ctest --test-dir build/Headless --output-on-failure
```

Прошли 6/6 групп. CMake не ищет Qt (поэтому указанный запрет Qt5 отмечается
как неиспользованная переменная). `ldd` CLI/TUI не содержит libQt.

## Физические данные и sparse

Sparse-проверка ограничивает адресное пространство процесса 256 МиБ.
Для ASan этот лимит отключён, поскольку санитайзер резервирует большое
виртуальное адресное пространство. Тест не читает все нулевые терабайтные holes
и не измеряет скорость полного сканирования 1 ТиБ.

Отдельно проверен полностью записанный файл **1 073 741 997 байт**:

```bash
python3 tools/validation/check_filled_file.py bin/Release/myhexeditor-cli
```

При лимите адресного пространства 256 МиБ выполнены SHA-256, правка последнего
байта с полным сохранением в другой файл и SHA-256 результата. Результат
сопоставлен с независимым потоковым hashlib. Пиковый RSS дочерних процессов —
14 668 КиБ; времена одного запуска: 4,67 с, 2,64 с, 3,23 с соответственно.
Это измерение данной машины с файловым кэшем, а не обещание скорости на любом
носителе. Проверка требует около 2,1 ГиБ свободного диска.

## DEB

Зависимости вычисляет `dpkg-shlibdeps`, GUI/CLI/TUI не зависят друг от друга.
Lintian проверяет три пакета. Единственное заданное исключение —
`dir-or-file-in-opt`: `/opt/myHexEditor` выбран по требованию проекта.
Остальные ошибки и предупреждения не подавляются.

`test/packaging/verify_installed.sh` предназначен для одноразового контейнера
Astra с минимальной базовой системой. Он устанавливает CLI через APT,
проверяет отсутствие Qt, устанавливает GUI/TUI с зависимостями, запускает
программы, проверяет файлы через dpkg, повторную установку и purge.
На рабочей системе этот скрипт запускать не нужно.

Проверка успешно выполнена в контейнере с базой Astra 1.8 из официального
репозитория, созданной через `debootstrap --foreign --variant=minbase` и
вторую стадию внутри Docker. Установлены все три пакета, GUI запущен с
offscreen-плагином; повторная установка и purge прошли. На машине разработки
сам редактор через DEB не устанавливался. Для повторения после создания такой
одноразовой базы подключите каталог `deb` как `/packages` и выполните
`bash /path/to/test/packaging/verify_installed.sh /packages` внутри контейнера.

## Границы проверок

Тесты не доказывают отсутствие всех дефектов. Не проверены физические полные
100 ГиБ/1 ТиБ, отключение питания, отказ контроллера, сетевые файловые системы,
все режимы мандатного контроля Astra и работа на иных архитектурах.
Запись на пользовательские диски/устройства при испытаниях не выполнялась.
