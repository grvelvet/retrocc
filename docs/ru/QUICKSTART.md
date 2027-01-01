# Быстрый старт RetroCC (за 10 минут)

*Язык / Language: [English](../en/QUICKSTART.md) | **Русский***

← [README](../../README.ru.md) · [Игры](GAMES.md) · **Быстрый старт** · [Портирование](PORTING.md) · [Инструменты](TOOLS.md) · [Темы](THEMING.md) · [Справочник](REFERENCE.md)

Линейный туториал от клонирования репозитория до **поимки первого аудиохука и проверки работы перехвата и оверлея** на базе **Zero-C++ профиля** (писать код на C++ не требуется). После проверки вы находите и распаковываете все аудиофайлы игры и скармливаете их транскрибатору (`dict_tool.py build`).

> **Совет:** не любите флаги командной строки? Запустите `python tools/dict_tool.py` без аргументов — откроется интерактивное меню на русском со всеми задачами (`probe`, `init`, `build`, `align`, `fingerprint`, `check`, `package`).

---

## Что понадобится

1. **Установите тулчейн сборки, Git и Python 3.10+** (одна команда `winget` на Windows):
   ```powershell
   winget install Kitware.CMake Ninja-build.Ninja MartinStorsjo.LLVM-MinGW.UCRT Git.Git Python.Python.3.13
   ```
   **После установки закройте и заново откройте PowerShell / терминал**, чтобы обновился `PATH` и команды `cmake`, `ninja`, `git`, `python` стали доступны. *(При первой конфигурации также нужен интернет для `FetchContent`: `safetyhook`, `zydis`, `imgui`, `vulkan_headers`.)*
2. **Клонируйте репозиторий:**
   ```powershell
   git clone https://github.com/grvelvet/retrocc.git
   cd retrocc
   ```

---

## Шаг 1. Разведка `.exe` игры (`probe`)

Запустите `dict_tool.py probe`, указав путь к `.exe` или папке игры:

```powershell
python tools/dict_tool.py probe "C:\Games\MyGame\game.exe"
```

Пример вывода (показывает разрядность, прокси-DLL, рендер/аудио API, игровые архивы с **подсказками по движку и распаковщику**, а также форматы роликов):
```text
Target   : game.exe (x86)
Proxy    : version.dll
Render   : DX9
Audio    : DirectSoundSensor
Archives : .pak(3), .fsb(2)
Unpack   : .fsb: FMOD audio bank (vgmstream / fsb_aud_extr) | .pak: id Tech 1/2 / GoldSrc / CryEngine (PakScape / QuickBMS)
Movies   : .bik(12)
Hint     : copy games/_template -> games/<game>, PROXY version, build x86 (.\build.bat x86 <game>)
```
*(Если `probe` распознаёт ZIP-совместимый `.pak`, либо `.pk3`/`.pk4`/`.crf`/`.zip`/`.iwd`/`.gro`/`.hpk`/`.kpf`, он пишет `dict_tool build reads directly` — распаковщик не нужен.)*

Зафиксируйте ключевые строки из вывода:
- **`Target`** — имя исполняемого файла и разрядность (`x86` или `x64`).
- **`Proxy`** — какую системную DLL импортирует игра (`version.dll`, `winmm.dll` или `dinput8.dll`). В `CMakeLists.txt` указывайте короткое имя из строки `Hint` (`version`, `winmm` или `dinput8`).
- **`Audio`** — обнаруженный аудио-API. Соответствие токенам `HOOKS`:

  | Вывод `probe` | Токен `HOOKS` |
  | --- | --- |
  | `OpenALSensor` | `openal` |
  | `DirectSoundSensor` | `dsound` |
  | `MilesSensor (mss32.dll)` | `miles` |
  | `CrySoundSensor (crysound.dll)` | `crysound` |
  | `XAudio2Sensor` | `xaudio2` |
  | `winmm (waveOut/PlaySound ...)` | `waveout` |
  | Видеоролики в `Movies` | `media` |

  *(Если `probe` выводит `Custom (FMOD)`, `Custom (BASS)` или `not detected`, Zero-C++ шаблон не перехватит звук автоматически — понадобится свой сенсор на C++; см. [PORTING.md](PORTING.md).)*
- **`Movies`** — расширения видеороликов (например, `.ogv`, `.avi`, `.bik`), если они есть.
- **`Archives` / `Unpack`** — это эвристические подсказки по расширениям файлов и сигнатуре ZIP (например, `.pak` используют совершенно разные движки). Перед распаковкой стоит точно знать, на каком движке сделана игра и какой формат архивов в ней применяется. *(ZIP-архивы вроде `.pk3`, `.pk4`, `.crf`, `.zip`, `.iwd`, `.gro`, `.hpk`, `.kpf` и ZIP `.pak` передаются в `dict_tool.py build` напрямую.)*

---

## Шаг 2. Копирование `games/_template` в `games/<my_game>`

Скопируйте шаблон профиля:

```powershell
Copy-Item -Recurse games\_template games\my_game
```

1. Отредактируйте **`games/my_game/CMakeLists.txt`** по результатам `probe` (не добавляйте `SOURCES` — тогда автоматически подключится встроенный Zero-C++ `generic_profile.cpp`). Если в игре нет роликов, просто уберите `media`:
   ```cmake
   retrocc_add_game_dll(retrocc_my_game
       PROXY   version        # version | winmm | dinput8 (без суффикса _dll!)
       HOOKS   openal media   # openal | dsound | miles | crysound | xaudio2 | waveout | media
   )
   ```
2. Отредактируйте **`games/my_game/assets/retrocc/profile.ini`**: укажите `name`, `target_exe` и `hooks` (при использовании `media` задайте `movie_ext` и `movie_dir` — регистр не важен; `movie_before_open` и `movie_track_close` оставьте по умолчанию, меняйте только если титры роликов стартуют не вовремя или не гаснут при пропуске):
   ```ini
   [Profile]
   name = my_game
   target_exe = game.exe
   hooks = openal, media
   movie_ext = .ogv
   movie_dir = movie
   movie_before_open = 1
   movie_track_close = 0

   [General]
   profile = my_game
   lang = ru    ; стартовый язык до первого создания config.ini
   ```

---

## Шаг 3. Сборка прокси-DLL (`x64` или `x86`)

Запустите `build.bat` с нужной разрядностью (`x64` или `x86`; для Visual Studio MSVC используйте `x64-msvc` / `x86-msvc`):

```powershell
# 64-битная сборка:
.\build.bat x64 my_game

# 32-битная сборка:
.\build.bat x86 my_game
```

> **Полезно знать:**
> - На **первой сборке** этап `[1/3] Configure` молча скачивает зависимости (`FetchContent`) и может 1–2 минуты не выводить текст — это не зависание, просто дождитесь завершения.
> - При переключении между пресетами Ninja (`x64`/`x86`) и MSVC (`x64-msvc`/`x86-msvc`) для одной разрядности сначала удалите `build_x64\CMakeCache.txt` (или `build_x86\CMakeCache.txt`).

*(Под капотом `build.bat` вызывает `cmake --preset <arch> -DRETROCC_GAME=my_game`, `cmake --build --preset <arch>`, `ctest --preset <arch>` и `tools/check_isolation.py` из [CMakePresets.json](../../CMakePresets.json).)*

**Где лежит готовая DLL:**
- `x64` / `x86` (Ninja): `build_x64/<proxy>.dll` или `build_x86/<proxy>.dll` (например, `build_x86/version.dll`).
- `x64-msvc` / `x86-msvc`: `build_x64/Release/<proxy>.dll` или `build_x86/Release/<proxy>.dll`.

---

## Шаг 4. Установка DLL и стартового словаря

Замените `<game_dir>` на реальный путь к папке с игрой (например, `C:\Games\MyGame`):

1. Скопируйте собранную `<proxy>.dll` рядом с `.exe` игры (`<game_dir>/<proxy>.dll`).
2. Скопируйте папку `games/my_game/assets/retrocc/` в `<game_dir>/retrocc/`.
3. Создайте заготовку словаря:
   ```powershell
   python tools/dict_tool.py init "<game_dir>\retrocc\lang\ru"
   ```

---

## Шаг 5. Быстрый тест первого звука через `Audio Log`

> **Вручную ловить всю игру не нужно.** Шаги 5–6 нужны только для **одного тестового звука**, чтобы за минуту убедиться, что DLL, перехват аудио и оверлей работают. Для всей игры сразу используется `python tools/dict_tool.py build <папка_или_архив> <lang_dir>` — он пакетно посчитает `CRC32`, длительность и 64-битные отпечатки для всех файлов и при желании распознает речь через Whisper / внешний / HTTP ASR (см. [TOOLS.md](TOOLS.md)). Сам `Audio Log` остаётся для первого теста и точечной отладки редких звуков.

1. Запустите игру. RetroCC создаст `<game_dir>/retrocc.log` и `<game_dir>/retrocc/config.ini` *(если `lang = ru` не был задан в `profile.ini`, откройте **`F8`** → **`Субтитры`** и выберите `ru`)*.
   *(Если `retrocc.log` не появился или `F8` не открывается — проверьте имя прокси-DLL и разрядность `x86`/`x64` по [PORTING.md](PORTING.md#6-чеклист-отладки).)*
2. Перейдите в **`F8`** на вкладку **`Диагностика звука`** (`Audio Log`) и включите **`Лог неизвестных звуков`** (`Log Unmatched Audio`) — текст из всплывающей подсказки оверлея нельзя выделить, поэтому копировать хеши удобнее прямо из `retrocc.log`.
3. Вызовите в игре нужную реплику или звук. В таблице появится строка `MISS`, а в `retrocc.log` — запись вида:
   ```text
   audio: unmatched crc=0x1234abcd fp=0x0123456789abcdef fmt=22050Hz/1ch/16bit dur=1420ms rel=false dist=0
   ```

---

## Шаг 6. Добавление строки и проверка через `F10`

1. Откройте `<game_dir>/retrocc/lang/ru/subtitles.tsv` в редакторе с поддержкой UTF-8 (**VS Code** или **Notepad++** — не используйте Excel, он ломает кодировку и кавычки). Добавьте строку, разделяя колонки настоящим **`Tab`** (не пробелами), и подставьте пойманный `CRC32` (8 hex-символов без `0x`):
   ```tsv
   crc32_u8	sfx_id	sfx_define	speaker	duration_sec	priority	text_en	text_ru	fingerprint
   1234abcd	0	intro_line	NPC	2.50	8	Watch your step.	Смотри под ноги.	0000000000000000
   ```
2. Вернитесь в игру и нажмите **`F10`** — RetroCC перечитает `profile.ini`, `config.ini` и словари без перезапуска.
3. Повторите звук: на экране появится субтитр, а вверху **`Audio Log`** появится **новая** зелёная строка **`CRC`** (прежние строки `MISS` остаются в истории).

## Что делать дальше (сборка всего словаря)

Теперь, когда аудиохук и оверлей проверены, **не добавляйте реплики по одной** — обработайте всю игру разом:

1. **Найдите и распакуйте все аудиофайлы игры**, ориентируясь на строку `Unpack` из Шага 1 (если архив `.zip`/`.crf`/`.pk3` и т. д., `dict_tool.py build` читает его напрямую без распаковки).
2. **Скормите папку или архив со звуками транскрибатору:**
   ```powershell
   python tools/dict_tool.py build "D:\ExtractedAudio" "<game_dir>\retrocc\lang\ru" --lang en
   ```
   Он пакетно посчитает `CRC32`, длительности и 64-битные отпечатки и расшифрует речь через Whisper (либо через любой внешний CLI / HTTP ASR — см. [TOOLS.md](TOOLS.md)).
3. **Переведите и доведите до релиза:** переведите 8-ю колонку (`text_ru` — целевой текст для любого языка), выровняйте `.srt` ролики (`align`), проверьте словарь (`check --fix`) и соберите архив (`package`).

Подробные руководства:
- **[TOOLS.md](TOOLS.md)** — все возможности CLI/TUI, настройка Whisper на GPU, внешний/HTTP ASR, выравнивание `.srt` и упаковка релиза.
- **[PORTING.md](PORTING.md)** — многоуровневый поиск (`CRC`/`ID`/`RES`/`FP`), приоритеты, кулдауны, `.srt`-ролики и гибридные C++-профили.
- **[THEMING.md](THEMING.md)** — полный справочник `config.ini` / `profile.ini`, кастомные шрифты, цвета спикеров и `OverlayHooks`.
