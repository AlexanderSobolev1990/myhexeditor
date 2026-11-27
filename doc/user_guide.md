# Руководство

## Графическое окно

Откройте файл через Ctrl+O или перетаскиванием. Новые файлы создаются Ctrl+N.
Две HEX-цифры вводят один байт и образуют один шаг Undo; первая цифра до ввода
второй не меняет документ. Tab переключает ввод HEX/текст, Insert переключает
вставку/перезапись, Delete удаляет выделение или байт. Ctrl+Z/Ctrl+Shift+Z —
Undo/Redo. Переключатель «Только чтение» блокирует правку.

Ctrl+G принимает точный адрес (DEC или `0xHEX`), Ctrl+L задаёт диапазон.
Поиск доступен через Ctrl+F; F3/Shift+F3 переходят между совпадениями.
HEX-шаблон допускает маску полубайтов: `DE A? ?? EF`. Текстовый поиск использует
выбранную кодировку; игнорирование регистра распространяется на ASCII.
«Заменить все» использует HEX-байты замены и один шаг Undo.

Панель интерпретатора показывает числа в выбранном порядке байтов и x86-64
инструкции возле курсора. Отдельные команды открывают сравнение с другим файлом,
контрольные суммы и XOR-экспорт. Сравнение показывает второй вид рядом и
синхронизирует курсор/прокрутку. Результаты поиска, сравнения и закладки открываются
в таблице; переход к результату проверяет актуальность документа.

Разметка TAG имеет исключённую правую границу внутри ядра, при обмене с
wxHexEditor она переводится в его включённую границу. `file.bin.tags`
подхватывается при открытии `file.bin`. «Применить шаблон» прибавляет адрес
курсора к диапазонам TAG. Разметка сдвигается при редактировании и участвует
в Undo/Redo данных. Сохраняйте её отдельной командой «Экспорт TAG»; сохранение
бинарного файла само по себе не экспортирует пользовательский TAG-файл.

Ctrl+C копирует HEX, Ctrl+Shift+C — форматированный дамп. Бинарный буфер
больше 1 МиБ остаётся внутри приложения, чтобы не перегружать системный clipboard.
Текст из других приложений кодируется в выбранной кодировке; недопустимые символы
дают ошибку. UTF-8/UTF-16 отображаются в байтовой сетке, а не как текстовый редактор.

## Терминал

```bash
myhexeditor-tui file.bin
myhexeditor-tui -r first.bin second.bin
```

| Клавиши | Действие |
| --- | --- |
| Стрелки, PgUp/PgDn, Home/End | Навигация |
| Tab, Insert, F4 | HEX/ASCII, вставка/перезапись, только чтение |
| F2 / Ctrl+S | Сохранение |
| F3 / Ctrl+N / Shift+F3 | Задать поиск / следующее / предыдущее |
| F5, Ctrl+L, F6 | Адрес, диапазон, начало выделения |
| F7, F8 / Delete | Заполнение, удаление |
| F9 / Ctrl+Z, Ctrl+Y | Undo, Redo |
| Ctrl+O, F11/F12 | Открыть документ, переключить документ |
| Ctrl+E, Ctrl+P, Ctrl+D | Экспорт, интерпретатор, x86-64 |
| Ctrl+K, Ctrl+G, `]` | Хеш, сравнение, следующее различие |
| Escape | Отменить ввод или текущую операцию |
| F1, F10 / Ctrl+Q | Справка, выход |

Нужен терминал минимум 58×8. Текстовый ввод TUI ограничен ASCII, интерфейс
английский. Контрольная точка записывается после каждого завершённого изменения.

## CLI

```bash
myhexeditor-cli info file.bin --json
myhexeditor-cli dump file.bin --offset 0x100 --length 128
myhexeditor-cli find file.bin --hex 'DE A? ?? EF' --json
myhexeditor-cli find file.bin --text abc --backward --limit 10
myhexeditor-cli compare first.bin second.bin --json
myhexeditor-cli hash file.bin --algorithm crc32
myhexeditor-cli interpret file.bin --offset 16 --big-endian
myhexeditor-cli disassemble file.bin --offset 0x100 --length 256 --bits 64
myhexeditor-cli patch file.bin --offset 0x100 --hex '00 FF' --output patched.bin
myhexeditor-cli insert file.bin --offset 16 --input fragment.bin --output inserted.bin
myhexeditor-cli delete file.bin --offset 16 --length 4 --output shorter.bin
myhexeditor-cli fill file.bin --offset 16 --length 32 --hex 'AA 55' --output filled.bin
myhexeditor-cli replace file.bin --text abc --with '41 42' --output replaced.bin
myhexeditor-cli extract file.bin --offset 16 --length 32 --output fragment.bin
myhexeditor-cli xor file.bin --hex 'AA' --output xor.bin
myhexeditor-cli tags file.bin --input file.bin.tags --json
```

Для осознанной замены исходного файла используйте `--in-place` вместо `--output`.
Одновременная передача этих параметров отклоняется. Текст в CLI — UTF-8.
`--json` выдаёт NDJSON для команд, у которых есть структурированный результат.
Коды завершения: 0 — успех, 1 — совпадений нет или найдены различия, 2 — ошибка,
130 — отмена сигналом. `--` завершает разбор опций перед необычным именем файла.
Ctrl+C прерывает потоковую операцию; до атомарной замены исходник сохраняется.

## Восстановление

GUI при запуске предлагает неактивные аварийные сессии. В терминале:

```bash
myhexeditor-cli sessions
myhexeditor-cli recover /path/to/session-XXXXXX --output recovered.bin
myhexeditor-tui --recover /path/to/session-XXXXXX
```

Исходные файлы должны оставаться доступны и соответствовать отпечаткам сессии.
Не удаляйте spool и скрытые `.myhexeditor-history-*`, пока сессия нужна для
восстановления. Обычное закрытие удаляет временные данные. GUI создаёт контрольную
точку через секунду после последней правки; резкое завершение может потерять
последнюю секунду работы. Падение питания и восстановление носителя с ошибками
требуют отдельного испытания на целевой системе.
