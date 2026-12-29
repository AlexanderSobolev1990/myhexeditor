# Руководство / User guide

Адреса задаются десятичным числом или с префиксом `0x`. В GUI/TUI две HEX-цифры вводят один байт. /
Offsets accept decimal numbers or the `0x` prefix. In GUI/TUI, two HEX digits enter one byte.

## 1. Графическое окно / GUI

Файлы и новые документы открываются только для чтения. **Edit mode** разрешает правку
текущей вкладки и становится красным. **Insert mode** включает вставку; выключенный флажок
означает перезапись. Оба флажка по умолчанию выключены и независимы для каждой вкладки. /
Files and new documents open read-only. **Edit mode** enables editing in the current tab
and turns red. **Insert mode** enables insertion; an unchecked box means overwrite.
Both boxes start unchecked and are independent for each tab.

Панель под меню закреплена сверху: её нельзя перемещать или отделять от окна.
На ней находятся Save, Undo, Redo и переключатели режимов. New/Open доступны в меню «Файл»;
переход к адресу — в меню «Поиск» и по Ctrl+G. Save, Undo и Redo доступны только когда
операция применима к текущей вкладке; на время фоновой операции они блокируются. /
The toolbar is fixed below the menu and cannot be moved or detached. It contains Save,
Undo, Redo and the mode switches. New/Open are in File; Go to offset is in Search and on Ctrl+G.
Save, Undo and Redo are enabled only when applicable to the current tab and are disabled during background work.

Звёздочка `*` у имени вкладки и в заголовке окна означает несохранённую версию данных.
Постоянный индикатор в строке состояния показывает «Данные изменены», «Без изменений» или «Новый файл».
Точка отсчёта — открытие файла или последнее успешное сохранение. Undo/Redo обновляют индикатор;
отмена сохранения и выключение Edit mode его не сбрасывают. Сохранение не очищает историю Undo. /
An asterisk `*` beside a tab name and in the window title marks an unsaved data version.
A permanent status indicator shows Data modified, Unmodified or New file. The reference state is
the opened file or the last successful save. Undo/Redo update the indicator; cancelling a save
or turning Edit mode off does not clear it. Saving keeps undo history.

Одинаковые замены диапазонов до 1 МиБ не создают новую правку. Индикатор отслеживает состояние
истории; ручное восстановление прежних байтов несколькими правками может оставить звёздочку. /
Identical replacements of ranges up to 1 MiB do not create an edit. The indicator tracks history
states; manually restoring earlier bytes through several edits may leave the asterisk visible.

| Клавиши / Keys | Действие / Action |
| --- | --- |
| Ctrl+O, Ctrl+N | Открыть, создать / Open, new |
| Tab, Shift+Tab | Следующая, предыдущая вкладка / Next, previous tab |
| F6 | Переключить HEX/текст / Toggle HEX/text |
| Insert, Delete | Вставка/перезапись, удаление / Insert/overwrite, delete |
| Ctrl+Z, Ctrl+Shift+Z | Отмена, повтор / Undo, redo |
| Ctrl+F, F3, Shift+F3 | Поиск, следующее, предыдущее совпадение / Search, next, previous match |
| Ctrl+G, Ctrl+L | Перейти к адресу, выделить диапазон / Go to offset, select range |
| Ctrl+C, Ctrl+Shift+C, Ctrl+V | Копировать HEX, копировать дамп, вставить / Copy HEX, copy dump, paste |
| Ctrl+S, Ctrl+Shift+S | Сохранить, сохранить как / Save, save as |

Tab переключает файлы при фокусе в редакторе или на вкладках; в полях ввода он перемещает фокус.
Выделение мышью включает оба крайних байта независимо от направления. /
Tab switches files when the editor or tab bar has focus; in input fields it moves focus.
Mouse selection includes both endpoint bytes in either direction.

Сохранение исходника требует подтверждения; по умолчанию выбрана отмена.
Для копии файла в режиме только чтения используйте «Сохранить как».
Выключение **Edit mode** оставляет несохранённые правки в документе. /
Saving the source requires confirmation, with Cancel selected by default.
Use Save As to create a copy while read-only.
Turning **Edit mode** off keeps unsaved edits in the document.

HEX-поиск принимает маски, например `DE A? ?? EF`. Текстовый поиск использует UTF-8;
игнорирование регистра распространяется на ASCII. Сравнение, хеши и XOR-экспорт доступны в «Инструменты». /
HEX search accepts masks such as `DE A? ?? EF`. Text search uses UTF-8;
case-insensitive matching applies to ASCII. Comparison, hashes and XOR export are available under Tools.

Файл `file.bin.tags` загружается вместе с `file.bin`; TAG wxHexEditor можно импортировать
и применять как шаблон относительно курсора. Сохраняйте разметку командой «Экспорт TAG». /
A `file.bin.tags` file loads alongside `file.bin`; wxHexEditor TAG files can be imported
and applied as templates relative to the cursor. Save annotations with Export TAG.

Несохранённая разметка отмечается отдельно: `[TAG*]` на вкладке и «TAG: изменена» в строке состояния.
Обычный Save сохраняет данные; «Экспорт TAG» сохраняет разметку и снимает её отметку.
Выбранная кодировка независима для каждой вкладки; список кодировок показывает значение активной вкладки. /
Unsaved annotations have a separate `[TAG*]` tab marker and TAG: modified status indicator.
Save writes the binary data; Export TAG writes the annotations and clears their marker.
Each tab has its own encoding, and the encoding selector follows the active tab.

Язык выбирается в «Настройки → Язык / Language» и применяется после перезапуска.
Настройки: `$XDG_CONFIG_HOME/myhexeditor/myhexeditor.conf`, по умолчанию
`~/.config/myhexeditor/myhexeditor.conf`. /
Choose the language under Settings → Язык / Language and restart the application.
Settings: `$XDG_CONFIG_HOME/myhexeditor/myhexeditor.conf`, defaulting to
`~/.config/myhexeditor/myhexeditor.conf`.

## 2. Терминал / TUI

```bash
myhexeditor-tui first.bin second.bin
```

Каждый файл открывается в RO. F4 включает RW, выделенный красным.
OVR означает перезапись, INS — вставку. Текстовый ввод ограничен ASCII; нужен моноширинный шрифт. /
Each file opens in RO mode. F4 enables RW, shown in red.
OVR means overwrite and INS means insert. Text input is limited to ASCII; use a monospace font.

| Клавиши / Keys | Действие / Action |
| --- | --- |
| Стрелки / Arrows, PgUp/PgDn, Home/End | Навигация / Navigate |
| Tab, Insert, F4 | HEX/ASCII, вставка/перезапись, RO/RW / HEX/ASCII, insert/overwrite, RO/RW |
| F2 | Включить/выключить выделение Mark / Toggle Mark selection |
| F3, Ctrl+F | Поиск HEX, поиск буквального ASCII / HEX search, literal ASCII search |
| Ctrl+N, Shift+F3 | Следующее, предыдущее совпадение / Next, previous match |
| F5, Ctrl+L | Адрес, диапазон по началу и длине / Offset, range by start and length |
| F6 | Сохранить / Save |
| F7, F8/Delete | Заполнить, удалить / Fill, delete |
| F9/Ctrl+Z, Ctrl+Y | Отмена, повтор / Undo, redo |
| Ctrl+O | Открыть файл / Open file |
| Ctrl+F11, Ctrl+F12 | Следующий, предыдущий файл / Next, previous file |
| Ctrl+B | Цикл 8 → 16 → 32 → 8 байт в строке / Cycle 8 → 16 → 32 → 8 bytes per row |
| Ctrl+A | Переключить адреса HEX/DEC / Toggle HEX/DEC offsets |
| Ctrl+S/Ctrl+P | Показать/скрыть интерпретатор / Show/hide interpreter |
| Ctrl+T, Ctrl+U | LE/BE, знаковые/беззнаковые значения / LE/BE, signed/unsigned values |
| Ctrl+E, Ctrl+D | Экспорт, дизассемблер x86-64 / Export, x86-64 disassembler |
| Ctrl+K, Ctrl+G, `]` | Хеш, сравнение, следующее различие / Hash, compare, next difference |
| Escape | Отмена ввода, операции или Mark / Cancel input, operation or Mark |
| F1, F10/Ctrl+Q | Справка, выход / Help, quit |

Mark включает исходный байт и байт под курсором при движении в обе стороны; выделение зелёное.
Поиск повторяется с переходом через конец файла. В узком окне число видимых байтов временно уменьшается.
Интерпретатору нужно не менее 100×24 символов. /
Mark includes the anchor and cursor bytes in either direction; selection is green.
Repeated search wraps around the file. Narrow windows temporarily show fewer bytes per row.
The interpreter requires at least 100×24 terminal cells.

При выходе из изменённого файла достаточно одной клавиши без Enter:
Y — сохранить, N — выйти без сохранения, C/Escape/Enter — отменить выход. Регистр букв не важен. /
When quitting a modified file, press one key without Enter:
Y saves, N quits without saving, and C/Escape/Enter cancels quitting. Letter case does not matter.

## 3. Интерпретатор / Interpreter

GUI и TUI показывают Binary, ASCII, целые 8/16/32/64 бит, Float, Double и UnixTime 32/64.
Используются первые восемь байтов выделения либо байты под курсором; недостающие байты не дополняются.
Порядок байтов и знак меняются переключателями GUI или Ctrl+T/Ctrl+U в TUI. /
GUI and TUI show Binary, ASCII, 8/16/32/64-bit integers, Float, Double and UnixTime 32/64.
They use the first eight selected bytes or bytes at the cursor; missing bytes are not padded.
Change byte order and signedness with GUI controls or Ctrl+T/Ctrl+U in TUI.

UnixTime — секунды с 1970-01-01 00:00:00 UTC. Местный часовой пояс не применяется.
При нехватке байтов значение отсутствует; даты вне годов 0001–9999 помечаются как недопустимые. /
UnixTime counts seconds since 1970-01-01 00:00:00 UTC. The local time zone is not applied.
Values are unavailable when bytes are missing; dates outside years 0001–9999 are marked invalid.

## 4. CLI

```bash
myhexeditor-cli --help
myhexeditor-cli info file.bin --json
myhexeditor-cli find file.bin --hex 'DE A? ?? EF' --json
myhexeditor-cli compare first.bin second.bin --json
myhexeditor-cli hash file.bin --algorithm sha256
myhexeditor-cli patch file.bin --offset 0x100 --hex '00 FF' --output patched.bin
myhexeditor-cli extract file.bin --offset 16 --length 32 --output fragment.bin
```

`--output` пишет результат в другой файл. Для замены исходника используйте `--in-place`;
для перезаписи существующего вывода — `--force`. Ctrl+C отменяет длительную операцию. /
`--output` writes to another file. Use `--in-place` to replace the source
and `--force` to overwrite an existing output file. Ctrl+C cancels a long operation.

`--json` выдаёт NDJSON для поддерживаемых команд. Коды выхода: 0 — успех,
1 — совпадений нет или есть различия, 2 — ошибка, 130 — отмена сигналом. /
`--json` emits NDJSON for supported commands. Exit codes: 0 means success,
1 means no matches or files differ, 2 means error, and 130 means interrupted by a signal.

## 5. Восстановление / Recovery

Сессии находятся в `$XDG_STATE_HOME/myhexeditor`, по умолчанию — `~/.local/state/myhexeditor`.
GUI предлагает восстановление при запуске; для CLI/TUI используйте: /
Sessions are stored in `$XDG_STATE_HOME/myhexeditor`, defaulting to `~/.local/state/myhexeditor`.
The GUI offers recovery at startup; for CLI/TUI use:

```bash
myhexeditor-cli sessions
myhexeditor-cli recover /path/to/session-XXXXXX --output recovered.bin
myhexeditor-tui --recover /path/to/session-XXXXXX
```

GUI создаёт контрольную точку через секунду после последней правки, TUI — после каждого завершённого изменения.
Восстанавливается последняя контрольная точка без истории Undo предыдущего процесса. /
The GUI checkpoints one second after the last edit; the TUI checkpoints each completed edit.
Recovery restores the latest checkpoint without the previous process's undo history.

После возврата через Undo к сохранённому состоянию устаревшая контрольная точка удаляется,
если нет несохранённой TAG-разметки. Отменённые правки не предлагаются к восстановлению. /
After undoing back to the saved state, the stale checkpoint is removed when there are no
unsaved TAG annotations. Undone edits are no longer offered for recovery.

Файлы-источники должны оставаться доступны и соответствовать контрольной точке. Сохраняйте файлы сессии
и скрытые `.myhexeditor-history-*`, пока нужно восстановление; обычное закрытие очищает сессию.
Для сохранения нужно место на диске под результат и удерживаемую историю. /
Source files must remain accessible and match the checkpoint. Keep session files
and hidden `.myhexeditor-history-*` files while recovery is needed; normal closing clears the session.
Saving requires disk space for the result and retained history.
