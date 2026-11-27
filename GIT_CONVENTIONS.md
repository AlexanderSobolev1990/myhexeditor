# Git conventions

## Имена веток

Формат ветки:

```text
<product>/<type>/<purpose>
```

Состав имени:

| Префикс | Значение |
| --- | --- |
| `product` | название изделия |
| `type` | `dev` или `prod`: разработка или продакшн |
| `purpose` | назначение ветки |

Примеры:

```text
108G6/dev/spm
114G6/dev/base
125G6/prod/release
```

## Имена коммитов

Формат сообщения:

```text
<prefix>: <what changed>
```

Основные префиксы:

| Префикс | Значение |
| --- | --- |
| `add` | добавлены файлы, target, зависимость или новая возможность |
| `upd` | обновлено существующее поведение или структура проекта |
| `fix` | исправлена ошибка |
| `refactor` | изменена организация кода без изменения поведения |
| `del` | удалены устаревшие файлы или код |
| `build` | изменены CMake, скрипты сборки, зависимости или пакетирование |
| `docs` | изменена документация |
| `test` | изменены тесты |

Примеры:

```text
del: dev workspace notes
build: track cereal third-party dependency
refactor: use source id build info
docs: simplify project brief
```
