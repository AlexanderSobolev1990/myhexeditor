# Архитектура / Architecture

## 1. Компоненты / Components

Общее ядро — статическая библиотека C++14 без зависимости от Qt.
GUI использует Qt Widgets, TUI — ncursesw; CLI работает без графической среды. /
The shared core is a static C++14 library without a Qt dependency.
The GUI uses Qt Widgets, the TUI uses ncursesw, and the CLI requires no graphical environment.

```text
src/gui (Qt Widgets)   src/tui (ncursesw)   src/cli
          \                  |               /
               src/analysis
                     |
                  src/core
                     |
                   src/io
```

## 2. Документ и большие файлы / Document and large files

`Document` хранит диапазоны исходного файла и правок в персистентном AVL-дереве.
Неизменяемые снимки `Snapshot` позволяют читать данные в фоновых задачах.
Размеры и адреса — 64-битные, с верхним пределом `INT64_MAX`. /
`Document` stores source and edited ranges in a persistent AVL tree.
Immutable `Snapshot` objects allow background tasks to read data.
Sizes and offsets are 64-bit, with an `INT64_MAX` upper bound.

Исходник читается частями через `pread`; новые байты добавляются в дисковый журнал.
Повторяющиеся шаблоны представлены без хранения всего диапазона.
Потоковые операции используют буферы по 1 МиБ. /
The source is read in chunks through `pread`; new bytes are appended to a disk-backed file.
Repeating patterns are represented without storing the entire range.
Streaming operations use 1 MiB buffers.

История Undo ограничена 4096 состояниями. Журнал правок накапливает данные до закрытия сессии;
расход памяти зависит от числа правок, а расход диска — от добавленных данных и истории. /
Undo history is limited to 4096 states. The edit file retains appended data until the session closes;
memory use depends on the number of edits, while disk use depends on added data and retained history.

Признак `dirty()` сравнивает идентичность текущего и сохранённого снимков; Save переносит сохранённую
точку, сохраняя Undo/Redo. Для одинаковых замен до 1 МиБ новая версия не создаётся; больших диапазонов
эта проверка не сканирует. Это признак версии истории, а не полное побайтовое сравнение с файлом. /
`dirty()` compares current and saved snapshot identities. Save moves the saved point while retaining
undo/redo. Identical replacements up to 1 MiB do not create a version; this check does not scan larger
ranges. The flag identifies a history version rather than performing a full byte comparison with the file.

## 3. Сохранение и восстановление / Saving and recovery

Сохранение проверяет назначение, пишет временный файл рядом с ним, выполняет `fsync`,
`rename` и `fsync` каталога. Исходные inode удерживаются для Undo после сохранения.
Обнаруженные внешние изменения блокируют операцию; `flock` является рекомендательной блокировкой. /
Saving validates the destination, writes a temporary file beside it, then calls `fsync`,
`rename` and directory `fsync`. Source inodes are retained for undo after saving.
Detected external changes block the operation; `flock` is an advisory lock.

Контрольная точка содержит снимок документа, ссылки на источники и SHA-256.
Данные правок синхронизируются до замены файла контрольной точки.
Каталоги сессий имеют права 0700, файлы — 0600; активная сессия защищена блокировкой. /
A checkpoint contains the document snapshot, source references and SHA-256 checksums.
Edited data is synchronized before the checkpoint file is replaced.
Session directories use mode 0700 and files use 0600; a lock protects active sessions.

Контрольная точка чистого документа удаляется с синхронизацией каталога, чтобы после аварии
не восстановились отменённые правки. Несохранённая разметка GUI сохраняет свою контрольную точку
даже при чистых бинарных данных. Файлы истории при этом остаются доступны Undo/Redo. /
A clean document invalidates its checkpoint and syncs the directory so a crash cannot restore
undone edits. Unsaved GUI annotations retain a checkpoint even when the binary data is clean.
Undo/redo history files remain available.

## 4. Интерфейсы и анализ / Interfaces and analysis

GUI рисует только видимую область и выполняет длительные операции над снимками
через `std::async`. Правка блокируется на время операции; прогресс и отмена передаются атомарно. /
The GUI draws only the visible area and runs long operations on snapshots
through `std::async`. Editing is disabled during an operation; progress and cancellation use atomics.

Поиск, сравнение и хеширование обрабатывают данные потоково.
Интерпретация чисел и UnixTime выполняется в ядре; даты рассчитываются в UTC.
Бинарные данные и разметка TAG сохраняются отдельными операциями. /
Search, comparison and hashing process data as streams.
Numeric and UnixTime interpretation runs in the core; dates are calculated in UTC.
Binary data and TAG annotations are saved in separate operations.
