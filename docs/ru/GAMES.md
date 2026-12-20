# Поддерживаемые игры и готовые профили

*Язык / Language: [English](../en/GAMES.md) | **Русский***

> **Примечание:** в репозитории хранятся исходный код движка RetroCC и конфиги профилей (`profile.ini`). Сами паки субтитров (`retrocc/lang/<lang>/subtitles.tsv`, `.srt`) в репозиторий не включены — вы можете собрать их самостоятельно через [TOOLS.md](TOOLS.md) или подключить отдельно распространяемый пак.

| Игра / Профиль | Целевой `.exe` | Разрядность | Прокси-DLL | Аудио / Рендер | Заметки профиля |
| --- | --- | --- | --- | --- | --- |
| **Blood: Fresh Supply** (`blood_fs`) | `anuket_x64.exe` | x64 | `version.dll` | OpenAL + Media + `KexFontSensor` / `auto` (GL/VK) | [games/blood_fs/README.md](../../games/blood_fs/README.md) |
| **Manhunt** (`manhunt`) | `manhunt.exe` | x86 | `version.dll` | Miles + `NativeSubsSensor` / `auto` (DX8) | [games/manhunt/README.md](../../games/manhunt/README.md) |
| **Thief Gold** (`thief_gold`) | `THIEF.EXE` | x86 | `winmm.dll` | OpenAL + DirectSound + Media + `cSfxSlot::Start` / `auto` (DX9) | [games/thief_gold/README.md](../../games/thief_gold/README.md) |
| **Шаблон новой игры** (`_template`) | `*` (`profile.ini`) | x64 / x86 | `version.dll` | OpenAL + Media / `auto` | [Быстрый старт](QUICKSTART.md) · [Портирование](PORTING.md) |

---

## Установка и управление

1. Соберите прокси-DLL профиля по [PORTING.md](PORTING.md#сборка-из-исходников-x64--x86) (или распакуйте готовый релизный архив, если он доступен).
2. Скопируйте `<proxy>.dll` (`version.dll`, `winmm.dll` или `dinput8.dll`) и папку `retrocc/` (с `profile.ini` и `lang/<lang>/`) рядом с `.exe` игры.
3. Запустите игру:
   - **`F8`** — открыть меню настроек (выбор языка, темы `Game` / `Default` / `Custom`, `Ретро-стиль`, живой `Audio Log`).
   - **`F10`** — горячая перезагрузка `profile.ini`, `config.ini` и словарей субтитров.

---

## Частые проблемы и удаление

- **Удаление мода:** удалите `<proxy>.dll`, папку `retrocc/` и файл `retrocc.log` из папки игры. Оригинальные файлы игры не изменяются.
- **Конфликт с ASI-лоадерами и другими модами:** если в папке игры уже есть `version.dll`, `winmm.dll` или `dinput8.dll` от другого мода, пересоберите профиль с другим значением `PROXY` в `games/<profile>/CMakeLists.txt` (подробнее в [PORTING.md](PORTING.md#4-прокси-dll-совместимость-с-модами-и-горячие-клавиши)).
- **Ложные срабатывания антивируса:** RetroCC использует прокси-DLL и перехват вызовов (`SafetyHook`) для отрисовки оверлея, поэтому некоторые антивирусы могут реагировать на собранную DLL. Вы всегда можете проверить исходный код и собрать DLL самостоятельно.
