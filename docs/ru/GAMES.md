# Поддерживаемые игры и готовые профили

*Язык / Language: [English](../en/GAMES.md) | **Русский***

← [README](../../README.ru.md) · **Игры** · [Быстрый старт](QUICKSTART.md) · [Портирование](PORTING.md) · [Инструменты](TOOLS.md) · [Темы](THEMING.md) · [Справочник](REFERENCE.md)

> **Примечание (WIP):** сейчас в репозитории хранятся исходный код движка RetroCC и шаблон Zero-C++ (`games/_template/`). Конкретные игровые профили и паки субтитров (`blood_fs`, `manhunt`, `thief_gold`, `thief_remastered`) находятся в работе и пока не опубликованы — чтобы собрать собственный профиль уже сейчас, используйте `_template` по [QUICKSTART.md](QUICKSTART.md).

| Игра / Профиль | Целевой `.exe` | Разрядность | Прокси-DLL | Аудио / Рендер | Заметки профиля |
| --- | --- | --- | --- | --- | --- |
| **Blood: Fresh Supply** (`blood_fs`) | `anuket_x64.exe` | x64 | `version.dll` | OpenAL + Media + `KexFontSensor` / `auto` (GL/VK) | [games/blood_fs/README.md](../../games/blood_fs/README.md) |
| **Manhunt** (`manhunt`) | `manhunt.exe` | x86 | `version.dll` | Miles + `NativeSubsSensor` / `auto` (DX8) | [games/manhunt/README.md](../../games/manhunt/README.md) |
| **Thief Gold** (`thief_gold`) | `THIEF.EXE` | x86 | `winmm.dll` | OpenAL + DirectSound + Media + `cSfxSlot::Start` / `auto` (DX9) | [games/thief_gold/README.md](../../games/thief_gold/README.md) |
| **Thief: The Dark Project Remastered** (`thief_remastered`) | `Thief1Remastered.exe` | x64 | `winmm.dll` | `KexSndSensor` (`cKexSndMixer` / SDL3) + Media (`.webm`) / `auto` (Vulkan) | [games/thief_remastered/README.md](../../games/thief_remastered/README.md) |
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
- **Linux / Proton (Steam):** добавьте в параметры запуска `WINEDLLOVERRIDES="version=n,b" %command%` (подставьте `winmm` или `dinput8`, если используется другая прокси-DLL).
- **Ложные срабатывания антивируса:** RetroCC использует прокси-DLL и перехват вызовов (`SafetyHook`) для отрисовки оверлея, поэтому некоторые антивирусы могут реагировать на собранную DLL. Вы всегда можете проверить исходный код и собрать DLL самостоятельно.
