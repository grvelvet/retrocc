# Справочник инструментов моддера и сборки RetroCC

*Язык / Language: [English](../en/TOOLS.md) | **Русский***

← [README](../../README.ru.md) · [Игры](GAMES.md) · [Быстрый старт](QUICKSTART.md) · [Портирование](PORTING.md) · **Инструменты** · [Темы](THEMING.md) · [Справочник](REFERENCE.md)

## Содержание
- [1. Схема пайплайна моддера](#1-схема-пайплайна-моддера)
- [2. `tools/dict_tool.py` — единый CLI и TUI](#2-toolsdict_toolpy--единый-cli-и-tui)
- [3. Подключение нейросетей (`dict_tool.py build`) и постобработка](#3-подключение-нейросетей-dict_toolpy-build-и-постобработка)
- [4. Выравнивание `.srt` роликов (`dict_tool.py align`)](#4-выравнивание-srt-роликов-dict_toolpy-align)
- [5. 64-битные аудио-отпечатки (`dict_tool.py fingerprint`)](#5-64-битные-аудио-отпечатки-dict_toolpy-fingerprint)
- [6. Валидация словарей (`dict_tool.py check`)](#6-валидация-словарей-dict_toolpy-check)
- [7. Упаковка релизного `.zip` (`dict_tool.py package`)](#7-упаковка-релизного-zip-dict_toolpy-package)
- [8. `tools/check_isolation.py` — проверка изоляции слоёв](#8-toolscheck_isolationpy--проверка-изоляции-слоёв)
- [9. Внутренние модули (`tools/lib/`)](#9-внутренние-модули-toolslib)
- [10. Игровые офлайн-скрипты (`scripts/<game>/`)](#10-игровые-офлайн-скрипты-scriptsgame)

---

## 1. Схема пайплайна моддера

Все задачи моддера объединены в единой точке входа — **`tools/dict_tool.py`** (Python 3.10+). Базовые команды работают на стандартной библиотеке; для декодирования не-WAV форматов (`OGG`/`MP3`/`FLAC`/`WMA`/`AVI`) и встроенного Whisper установите опциональные пакеты из [tools/requirements.txt](../../tools/requirements.txt):

```powershell
pip install -r tools/requirements.txt
# Опционально для faster-whisper на NVIDIA GPU (Windows):
pip install nvidia-cublas-cu12 nvidia-cudnn-cu12
```

```text
1. Разведка .exe и архивов      ->  dict_tool.py probe <game.exe>
   (если архив не ZIP-формата — распакуйте WAV/OGG утилитой из строки `Unpack`)
2. Создание заготовок TSV       ->  dict_tool.py init <lang_dir>
3. Индексация аудио + ASR       ->  dict_tool.py build <audio_src> <lang_dir> [--asr ...]
   (только для 8-кол. TSV)      ->  dict_tool.py fingerprint <audio_src> --out <lang_dir>/fingerprints.tsv
4. Перевод и вычитка текста     ->  переведите 8-ю колонку (`text_ru` — целевой текст для ЛЮБОГО языка)
5. Выравнивание .srt роликов    ->  dict_tool.py align <lang_dir>/movies --media <game_movies>
6. Чистка и валидация TSV       ->  dict_tool.py check <lang_dir> --fix
7. Сборка релизного .zip        ->  dict_tool.py package --game-dir <game_dir> --game-name <game> --dll <dll>
```

*(Разработчики движка и CI также запускают `python -B tools/check_isolation.py` — см. [раздел 8](#8-toolscheck_isolationpy--проверка-изоляции-слоёв).)*

---

## 2. `tools/dict_tool.py` — единый CLI и TUI

**Интерактивный TUI:** запуск `python tools/dict_tool.py` без аргументов (или `python tools/dict_tool.py tui`) открывает двуязычное консольное меню RU/EN со всеми 7 сценариями (`probe`, `build`, `align`, `fingerprint`, `check`, `init`, `package`). В режиме `build` меню также спрашивает опциональные `prompt`, `min_speech_sec` и (для встроенного Whisper) `device` / `batch_size`. Язык определяется автоматически через `RETROCC_LANG`, `LC_ALL`, `LANG` или язык Windows.

### Обзор подкоманд

| Подкоманда | Аргументы / ключевые флаги | Описание |
| --- | --- | --- |
| `probe` | `<target>` | Разведка `.exe` или папки игры: разрядность (`x86`/`x64`), статические и delay-load импорты, локальные `.dll` (в корне и типичных подпапках `bin`/`system`/`win32`/`x64`/`x86`/`engine`), подходящие прокси (в `Hint:` сразу выводится `PROXY <stem>`), рендер/аудио API, подсказки по 40+ форматам архивов и видеоролики. |
| `init` | `<out_dir>` | Создать стартовые `speakers.tsv`, `subtitles.tsv`, `ui.tsv` и `docs.tsv` (существующие файлы не перезаписывает). |
| `build` | `<audio_src> <out_dir>` | Просканировать папку со звуками или ZIP-архив (`.zip`, `.crf`, `.pk3`, `.pk4`, `.iwd`, `.gro`, `.hpk`, `.kpf`, `PK\x03\x04`), посчитать `crc32_u8` PCM и 64-битный `fingerprint`, прогнать ASR, слить с `subtitles.tsv` (с бэкапом `subtitles.tsv.bak`), обновить `speakers.tsv` и провалидировать. |
| | `--model <name>` | Модель встроенного Whisper или поле `model` для HTTP API (`tiny`/`base`/`small`/`medium`/`large-v3`; по умолчанию `base`). |
| | `--lang <code>` | Код языка озвучки (по умолчанию `en`). |
| | `--speaker <id>` | Принудительный `speaker_id` (по умолчанию имя первой подпапки или `NPC`). |
| | `--asr <spec>` | Выбор ASR-бэкенда: пусто (встроенный Whisper), `none`/`off`/`no`, `http(s)://...`, пакетный CLI с `{dir}` или пофайловый CLI с `{wav}`. |
| | `--device <dev>` | Устройство Whisper: `auto` (CUDA `float16` → `int8_float16` → CPU `int8`), `cuda` или `cpu`. |
| | `--batch-size <n>` | Размер батча Whisper (`> 1` включает `BatchedInferencePipeline`; по умолчанию `1`). |
| | `--prompt <text>` | Опциональный `initial_prompt` (имена персонажей, термины лора) для Whisper или HTTP ASR. |
| | `--glossary <tsv>` | Опциональный 2-колоночный `glossary.tsv` — автоматически дописывает термины в `initial_prompt`. |
| | `--min-speech-sec <f>` | Клипы короче этого порога (в секундах) помечаются как `CC` / `[SFX]` (по умолчанию `0.45`). |
| | `--retranscribe` | Перераспознать даже те строки, у которых уже есть не-плейсхолдерный текст в `subtitles.tsv`. |
| `align` | `<srt_or_dir> [...]` | Сдвиг, нормализация (CPS / `subtitles.tsv`) и VAD-привязка `.srt` (см. [раздел 4](#4-выравнивание-srt-роликов-dict_toolpy-align)). |
| `fingerprint` | `<src> [--out <tsv>]` | Расчёт 64-битных Goertzel-отпечатков аудио (см. [раздел 5](#5-64-битные-аудио-отпечатки-dict_toolpy-fingerprint)). |
| `check` | `<dir_or_tsv> [...]` | Проверка `subtitles.tsv` и `speakers.tsv`; `--fix`, `--fix-priorities`, `--sync-cues`, `--audio-src`, `--long-sec 9.5`, `--strict-qa` (см. [раздел 6](#6-валидация-словарей-dict_toolpy-check)). |
| `cues` | `<audio_src> <lang_dir> [...]` | Авто-нарезка длинных клипов (`--min-dur 9.0`, `--max-chars 90`, `--max-cue-sec 8.0`) в канонические `cues/0x<crc32>.srt` по VAD или `--timestamps <whisperx.json>`. |
| `package` | `--game-dir <dir> --game-name <name> [...]` | Сборка релизного `.zip`-архива (см. [раздел 7](#7-упаковка-релизного-zip-dict_toolpy-package)). |
| `tui` | *(нет)* | Запустить интерактивное консольное меню. |

*(Скрытые алиасы обратной совместимости для `build`: `--no-whisper`, `--asr-cmd`, `--asr-batch-cmd`, `--asr-url`.)*

### Примеры запуска

```powershell
# 1. Разведка папки игры (выводит Target, Proxy, Render, Audio, Archives/Unpack с движком и распаковщиком, Movies)
python tools/dict_tool.py probe "C:\Games\MyGame"
# probe сопоставляет 40+ расширений архивов (и проверяет .pak на сигнатуру ZIP) как эвристическую подсказку.
# Расширения пересекаются (например, .pak), а .fsb/.bnk относятся к аудио-middleware, а не к движку,
# поэтому перед распаковкой ориентируйтесь на реальный движок и формат архивов игры.

# 2. Сборка каркаса словаря без нейросети
python tools/dict_tool.py build "D:\ExtractedAudio" "C:\Games\MyGame\retrocc\lang\ru" --asr none

# 3. Валидация и автопочинка BOM/CRLF/пустых строк/пробелов в папке языка
python tools/dict_tool.py check "C:\Games\MyGame\retrocc\lang\ru" --fix
```

---

## 3. Подключение нейросетей (`dict_tool.py build`) и постобработка

`dict_tool.py build` переводит каждый декодированный клип (`.wav`, `.ogg`, `.mp3`, `.flac`, `.wma`, `.aiff`, `.voc`) в **16 кГц моно signed 16-bit PCM** (цепочка PyAV → NumPy → чистый Python) и поддерживает 4 режима через флаг `--asr`:

| Режим | Значение `--asr` | Как работает |
| --- | --- | --- |
| **Встроенный `faster-whisper`** | *(не указывать)* | Локальный `faster-whisper` (`vad_filter=True`, `beam_size=5` или `BatchedInferencePipeline` при `--batch-size > 1`). На Windows автоматически добавляет `nvidia/cublas/bin` и `nvidia/cudnn/bin` из site-packages (для ускорения на NVIDIA GPU установите `nvidia-cublas-cu12` и `nvidia-cudnn-cu12`, иначе будет автоматический откат на CPU `int8`). |
| **Без нейросети** | `--asr none` (`off` / `no`) | Создаёт заготовки `[TODO:<stem>]` (и `[SFX]` для клипов `< --min-speech-sec`) с готовыми `crc32_u8`, `duration_sec` и `fingerprint`. |
| **Внешний пофайловый CLI** | `--asr "tool --in {wav}"` | Пишет временный 16 кГц моно WAV, подставляет `{wav}` (или дописывает путь в конец команды, если `{wav}` не указан) и читает текст из `stdout`. |
| **Внешний пакетный CLI** | `--asr "tool --dir {dir} --out {out}"` | Выгружает все клипы (`000000.wav`, …) и `manifest.tsv` (`<fname>\t<sfx_define>`) во временную папку `{dir}`. Читает TSV-строки `<id>\t<text>` из `{out}` (или `stdout`, если `{out}` не создан). |
| **HTTP ASR-сервер** | `--asr "http://127.0.0.1:8000/v1/audio/transcriptions"` | Отправляет OpenAI-совместимый `POST multipart/form-data` (`file=audio.wav`, `language`, `model` [по умолчанию `base` — указывайте `--model whisper-1` или имя модели сервера явно, если сервер этого требует], опционально `prompt`, таймаут 60 с). Разбирает JSON `{"text": "..."}` или обычный текст. |

### Примеры запуска

```powershell
# Встроенный Whisper (авто GPU/CPU, батчинг и подсказка лора)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --model large-v3 --lang en --batch-size 8 --prompt "Character1, Faction, Location"

# Внешний пофайловый CLI (например, whisper.cpp или свой скрипт)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --asr "whisper-cli.exe -m ggml-medium.bin -nt -f {wav}"

# Внешний пакетный CLI (загружает модель один раз на всю папку)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --asr "python my_asr_batch.py --dir {dir} --out {out}"

# Локальный OpenAI-совместимый HTTP ASR-сервер (faster-whisper-server, Speaches, vLLM)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --asr "http://127.0.0.1:8000/v1/audio/transcriptions" --model whisper-1 --lang en
```

### Памятка по постобработке после ASR
- **Чистка галлюцинаций:** `dict_tool.py` автоматически отбрасывает частые пустые и YouTube-артефакты (EN и RU фразы и подстроки: `thank you for watching`, `please subscribe`, `subtitles by`, `amara.org`, `see you in the next`, `субтитры сделал`, `спасибо за просмотр`, `подписывайтесь на канал`, `продолжение следует`, `редактор субтитров`, плюс однобуквенный шум), но на коротких вздохах, криках и помехах модель всё равно может «додумать» слова — проверьте строки с короткой длительностью (`duration_sec < 1.0`).
- **Вздохи, шаги и шумы:** уберите или переведите шаги игрока, кашель, взмахи оружием и зацикленный эмбиент (`*lp`) в лаконичные `[CC]`-ремарки (`speaker = CC`, `priority = 1`).
- **Спикеры и приоритеты:** сверьте `speakers.tsv` (имена и цвета) и расставьте приоритеты (`8–10` сюжет, `5–7` NPC, `2` враги) перед финальной валидацией.

---

## 4. Выравнивание `.srt` роликов (`dict_tool.py align`)

**Назначение:** сдвигает тайминги, нормализует длительность показа (по `subtitles.tsv` или скорости чтения CPS), устраняет наложения реплик и умеет привязывать старт реплик к началу речи по энергетическому VAD.

**Зависимости:** стандартная библиотека Python для `.srt`/`.wav`; для `--media` с видео/сжатым аудио (`.bik`, `.mp4`, `.avi`, `.ogg`, `.wmv`) требуется `ffmpeg` в `PATH`.

| Флаг | По умолчанию | Описание |
| --- | --- | --- |
| `target` | *(обязат.)* | Файл `.srt` или папка с `.srt`. |
| `--offset-ms` | `0` | Постоянный сдвиг в мс (например, `500` или `-300`). |
| `--min-ms` / `--max-ms` | `1200` / `12000` | Минимальная и максимальная длительность реплики в мс. |
| `--cps` | `16.0` | Скорость чтения в символах/сек (`0` отключает растяжение по CPS). |
| `--gap-ms` | `60` | Минимальный зазор между соседними репликами в мс. |
| `--tsv <path>` | `None` | Опциональный `subtitles.tsv` для подбора длительности по нормализованному тексту. |
| `--media <path>` | `None` | Видео/аудио файл или папка для VAD-привязки (кадры по 20 мс). |
| `--snap-window-ms` | `2500` | Максимальное окно (мс) привязки старта реплики к началу речи. |
| `--dry-run` | `false` | Только отчёт в консоль без изменения файлов. |

### Примеры запуска

```powershell
# Предпросмотр VAD-привязки и нормализации CPS по видеороликам
python tools/dict_tool.py align "<game_dir>\retrocc\lang\ru\movies" --media "<game_dir>\movies" --cps 16 --dry-run

# Сдвиг одного .srt файла на +350 мс с записью на диск
python tools/dict_tool.py align "<game_dir>\retrocc\lang\ru\movies\intro.srt" --offset-ms 350
```

---

## 5. 64-битные аудио-отпечатки (`dict_tool.py fingerprint`)

**Назначение:** вычисляет 64-битный перцептивный Goertzel-отпечаток звука (бит-в-бит совпадает с `src/core/subs/fingerprint.cpp` на сыром PCM), чтобы субтитры срабатывали даже после ресемплинга или перекодирования. Примечание: `dict_tool.py build` уже заполняет 9-ю колонку `fingerprint` автоматически; подкоманда `fingerprint` нужна для генерации sidecar-файла `fingerprints.tsv` к 8-колоночным словарям.

**Зависимости:** `.wav` читается нативно (`wave`); для `.ogg`, `.mp3`, `.flac` требуется `av` (PyAV).

### Примеры запуска

```powershell
# Генерация sidecar-файла fingerprints.tsv из папки или .crf-архива
python tools/dict_tool.py fingerprint "C:\Games\MyGame\snd.crf" --out "<game_dir>\retrocc\lang\ru\fingerprints.tsv"

# Проверка одного WAV-файла
python tools/dict_tool.py fingerprint "D:\Sounds\intro.wav"
```

---

## 6. Валидация словарей (`dict_tool.py check`)

**Назначение:** строгая предрелизная проверка `subtitles.tsv` (принимает как папку языка `<dir>`, так и прямой путь к `subtitles.tsv`):
- **Ошибки (exit `1`):** кодировка UTF-8, 8–12 колонок через Tab (`fingerprint`, `cues_file`, `layer`, `cooldown_group` опциональны), валидный и уникальный 8-символьный hex `crc32_u8` (или `-`/`0` при наличии `sfx_id`/`sfx_define`), уникальность `sfx_define`, непустой `speaker` (и наличие в `speakers.tsv`), `duration_sec > 0`, целочисленный `priority`, непустая 8-я колонка (`text_ru`) и валидный 16-символьный hex `fingerprint` в 9-й колонке.
- **QA-предупреждения (с `--strict-qa` дают exit `1`):** `[TODO...]`, `[SFX]` не на `CC`, неканонические/«сиротские» файлы в `cues/` (не `0x<8 hex>.srt` или нет в `subtitles.tsv`), битые/немонотонные/перекрывающиеся таймкоды в `.srt`, расхождение длины `cues/*.srt` с `duration_sec` или реальным WAV (`--audio-src`), блоки `.srt` длиннее `135` симв. или `9.0` с, неразбитые клипы (`>= --long-sec`, по умолчанию `9.5` с, или `>= 135` симв.) без `cues/*.srt`, substring-склейки (`text_en` >= 20 симв. внутри другой строки) и эвристика многоспикерности (`>= 5.5` с), аномалии длины перевода (`len(ru)/len(en)` `< 0.45` или `> 2.2` при `len(en) > 50`), конфликт спикера по начальному обращению (`"Имя, …"`), inline-склейки спикеров (`— Speaker:`) внутри `.srt`, высокая скорость чтения (`> --max-cps`, по умолчанию `22.0` симв/с), нарушения `--glossary <tsv>`, смешение «ты» и «вы» внутри группы (`*_1`, `*_2`, …) и риск блокировки `priority 3..5` фокусом диалога.
- **Флаг `--fix`:** убирает UTF-8 BOM, переводит переводы строк в LF, удаляет пустые строки и обрезает хвостовые пробелы.
- **Флаг `--fix-priorities`:** автоматически поднимает `priority 3..5 → 7` для не-`CC` строк внутри диалоговых групп с `priority >= 7`.
- **Флаг `--sync-cues`:** переносит текст из sidecar `cues/0x<crc32>.srt` (`.srt` — единый источник правды) в fallback-ячейку `text_ru` в `subtitles.tsv`.

**Зависимости:** только стандартная библиотека Python.

### Примеры запуска

```powershell
python tools/dict_tool.py check "<game_dir>\retrocc\lang\ru" --fix --fix-priorities --sync-cues
python tools/dict_tool.py check "<game_dir>\retrocc\lang\ru\subtitles.tsv" --speakers "<game_dir>\retrocc\lang\ru\speakers.tsv" --audio-src "<audio_dir_or_pak>" --glossary "scripts\<game>\glossary.tsv" --strict-qa
```

---

## 7. Упаковка релизного `.zip` (`dict_tool.py package`)

**Назначение:** собирает готовый архив релиза: прокси-DLL в корень `.zip`, все файлы из `<game_dir>/retrocc/` (кроме `*.log`) и краткий текстовый `retrocc/README.txt` на английском (генерируется автоматически с именем игры, DLL, версией движка и пака, если в `<game_dir>/retrocc/README.txt` ещё нет своего файла).

**Имя выходного архива:**
- `<out_dir>/<game>-v<pack>_RetroCC-v<engine>.zip`, если задан `--pack-version` или существует `<game_dir>/retrocc/PACK_VERSION`;
- `<out_dir>/RetroCC-v<engine>-<game>.zip` в остальных случаях.

| Флаг | По умолчанию | Описание |
| --- | --- | --- |
| `--game-dir` | *(обязат.)* | Папка игры, содержащая `retrocc/`. |
| `--game-name` | *(обязат.)* | Имя профиля/пака (например, `my_game`). |
| `--dll` | автопоиск | Явный путь к собранной прокси-DLL (например, `build_x86\winmm.dll`). Автопоиск проверяет `build_x64/` (`build_x64/Release/`) и `build_x86/` (`build_x86/Release/`); если найдены обе разрядности или несколько DLL, команда завершится с ошибкой и попросит указать `--dll`. |
| `--pack-version` | `retrocc/PACK_VERSION` | Переопределить версию пака субтитров. |
| `--out-dir` | `<repo>/dist` | Папка назначения для `.zip`. |
| `--repo` | корень репо | Путь к корню репозитория RetroCC. |

### Пример запуска

```powershell
python tools/dict_tool.py package --game-dir "C:\Games\MyGame" --game-name my_game --dll build_x86\version.dll --pack-version 1.0.0
```

---

## 8. `tools/check_isolation.py` — проверка изоляции слоёв

**Назначение:** отдельный скрипт для разработчиков и CI: динамически собирает имена профилей из `games/*/` (кроме `_*`) плюс legacy-токены (`caleb`, `garrett`, `hl2`, `half-life`), ищет их в `src/core/` (`.hpp`, `.h`, `.cpp`) и проверяет `games/<game>/` (`.hpp`, `.h`, `.cpp`, `.txt`) на перекрёстные ссылки между играми.

**Зависимости:** только стандартная библиотека Python. Поведение Python-инструментов покрыто тестами `tests/test_tools.py` (`python -B -m unittest discover -s tests -v`).

```powershell
python -B tools/check_isolation.py
```

---

## 9. Внутренние модули (`tools/lib/`)

Модули, которые подключает `tools/dict_tool.py`:
- **`tools/lib/pe_probe.py`** — разбор PE32/PE32+ заголовков и база подсказок по 40+ архивам (`probe`).
- **`tools/lib/audio_fp.py`** — 64-битные Goertzel-отпечатки и декодирование аудио (`fingerprint`, `build`).
- **`tools/lib/tsv_validate.py`** — строгий валидатор `subtitles.tsv` и `speakers.tsv` (`check`, `build`).
- **`tools/lib/srt_align.py`** — сдвиг `.srt`, нормализация CPS/TSV и VAD-привязка (`align`).
- **`tools/lib/packager.py`** — сборка релизных `.zip`-архивов (`package`).
- **`tools/lib/tui.py`** — двуязычное (RU/EN) интерактивное консольное меню (`tui`).

---

## 10. Игровые офлайн-скрипты (`scripts/<game>/`)

Офлайн-скрипты конкретных игр (для проприетарных кодеков или фиксированных таблиц спикеров) хранятся в `scripts/<game>/`, не смешиваясь ни с C++-профилями в `games/<game>/`, ни с универсальными утилитами в `tools/`. Для всех типовых игр начинайте с `tools/dict_tool.py`; выносите скрипт в `scripts/<game>/` только при наличии нестандартного кодека или распаковщика архивов.
