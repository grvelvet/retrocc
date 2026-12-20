# Справочник инструментов моддера и сборки RetroCC

*Язык / Language: [English](../en/TOOLS.md) | **Русский***

← [README](../../README.ru.md) · [Игры](GAMES.md) · [Быстрый старт](QUICKSTART.md) · [Портирование](PORTING.md) · **Инструменты** · [Темы](THEMING.md)

## Содержание
- [1. Схема пайплайна моддера](#1-схема-пайплайна-моддера)
- [2. `tools/dict_tool.py` — универсальный CLI и TUI](#2-toolsdict_toolpy--универсальный-cli-и-tui)
- [3. Подключение нейросетей (ASR) в `dict_tool.py` и постобработка](#3-подключение-нейросетей-asr-в-dict_toolpy-и-постобработка)
- [4. `tools/align_srt.py` — тайминги `.srt` и VAD-привязка](#4-toolsalign_srtpy--тайминги-srt-и-vad-привязка)
- [5. `tools/fingerprint_audio.py` — 64-битные аудио-отпечатки](#5-toolsfingerprint_audiopy--64-битные-аудио-отпечатки)
- [6. `tools/validate_tsv.py` — валидатор словарей](#6-toolsvalidate_tsvpy--валидатор-словарей)
- [7. `tools/package_release.py` — упаковка релизного `.zip`](#7-toolspackage_releasepy--упаковка-релизного-zip)
- [8. `tools/check_isolation.py` — проверка изоляции слоёв](#8-toolscheck_isolationpy--проверка-изоляции-слоёв)
- [9. Вспомогательные модули (`tools/lib/`)](#9-вспомогательные-модули-toolslib)
- [10. Игровые офлайн-скрипты (`scripts/<game>/`)](#10-игровые-офлайн-скрипты-scriptsgame)

---

## 1. Схема пайплайна моддера

Все скрипты требуют **Python 3.10+**. Опциональные зависимости для декодирования не-WAV форматов и встроенного Whisper перечислены в [tools/requirements.txt](../../tools/requirements.txt).

```text
1. Разведка .exe и архивов      ->  dict_tool.py probe <game.exe>
2. Создание заготовок TSV       ->  dict_tool.py init <lang_dir>
3. Индексация аудио + ASR       ->  dict_tool.py build <audio_src> <lang_dir> [--asr ...]
   (только для 8-кол. TSV)      ->  fingerprint_audio.py <audio_src> --out <lang_dir>/fingerprints.tsv
4. Выравнивание .srt роликов    ->  align_srt.py <lang_dir>/movies --media <game_movies>
5. Чистка и валидация TSV       ->  dict_tool.py check <lang_dir> --fix
                                    validate_tsv.py <lang_dir>/subtitles.tsv --speakers <lang_dir>/speakers.tsv
6. Проверка изоляции ядра       ->  python -B tools/check_isolation.py
7. Сборка релизного .zip        ->  package_release.py --game-dir <game_dir> --game-name <game> --dll <dll>
```

---

## 2. `tools/dict_tool.py` — универсальный CLI и TUI

**Назначение:** главный комбайн для разведки `.exe`, создания стартовых TSV, индексации аудио/архивов с распознаванием речи (ASR) и безопасным слиянием в `subtitles.tsv`, а также чистки и валидации словарей.

**Интерактивный TUI:** запуск `python tools/dict_tool.py` без аргументов (или `python tools/dict_tool.py tui`) открывает консольное меню с автоопределением языка RU/EN (через `RETROCC_LANG`, `LC_ALL`, `LANG` или язык Windows).

**Входные и выходные файлы:**
- `probe <target>`: читает PE-заголовки `.exe` и соседних `.dll`, сканирует архивы и ролики → выводит отчёт в консоль.
- `init <out_dir>`: создаёт шаблоны `speakers.tsv`, `subtitles.tsv`, `ui.tsv`, `docs.tsv` (уже существующие файлы не перезаписывает).
- `build <audio_src> <out_dir>`: читает папку со звуками или ZIP-совместимый архив (`.zip`, `.crf`, `.pk3`, `.pk4`, `.iwd`, `.gro`, `.hpk`, `.kpf` или любой файл с сигнатурой `PK\x03\x04`) с форматами `.wav`, `.ogg`, `.mp3`, `.flac`, `.wma`, `.aiff`, `.voc` → создаёт/обновляет `<out_dir>/subtitles.tsv` (сохраняя резервную копию `subtitles.tsv.bak`), дополняет `<out_dir>/speakers.tsv` и запускает `validate_tsv`.
- `check <dir> [--fix]`: проверяет `<dir>/subtitles.tsv` (и `<dir>/speakers.tsv`); при `--fix` убирает UTF-8 BOM, переводит переводы строк в LF, удаляет пустые строки и обрезает хвостовые пробелы во всех TSV-файлах в `<dir>`.

### Подкоманды и ключевые флаги

| Подкоманда | Аргументы / флаги | Описание |
| --- | --- | --- |
| `probe` | `<target>` | Разведка `.exe` или папки игры: разрядность (`x86`/`x64`), статические и delay-load импорты, соседние `.dll`, подходящие прокси (в `CMakeLists.txt` `PROXY` указывайте `version`/`winmm`/`dinput8` без `_dll`), рендер/аудио API, подсказки по 40+ форматам архивов и видеоролики. |
| `init` | `<out_dir>` | Создать стартовые `speakers.tsv`, `subtitles.tsv`, `ui.tsv` и `docs.tsv`. |
| `build` | `<audio_src> <out_dir>` | Просканировать аудио, посчитать `crc32_u8` декодированного PCM и 64-битный `fingerprint`, прогнать ASR и слить с существующим `subtitles.tsv` без затирания ручных переводов. |
| | `--model <name>` | Модель встроенного Whisper или поле `model` для HTTP API (`tiny`/`base`/`small`/`medium`/`large-v3`; по умолчанию `base`). |
| | `--lang <code>` | Код языка озвучки (по умолчанию `en`). |
| | `--speaker <id>` | Принудительный `speaker_id` (по умолчанию берётся из имени первой подпапки или `NPC`). |
| | `--asr <spec>` | Выбор ASR-бэкенда: пусто (встроенный Whisper), `none`/`off`/`no`, `http(s)://...`, пакетный CLI с `{dir}` или пофайловый CLI с `{wav}`. |
| | `--device <dev>` | Устройство Whisper: `auto` (CUDA `float16` → `int8_float16` → CPU `int8`), `cuda` или `cpu`. |
| | `--batch-size <n>` | Размер батча Whisper (`> 1` включает `BatchedInferencePipeline`; по умолчанию `1`). |
| | `--prompt <text>` | Опциональный `initial_prompt` (имена персонажей, термины лора) для Whisper или HTTP ASR. |
| | `--min-speech-sec <f>` | Клипы короче этого порога (в секундах) помечаются как `CC` / `[SFX]` (по умолчанию `0.45`). |
| | `--retranscribe` | Перераспознать даже те строки, у которых уже есть не-плейсхолдерный текст в `subtitles.tsv`. |
| `check` | `<dir> [--fix]` | Проверить `<dir>/subtitles.tsv` (и `speakers.tsv`, если есть). `--fix` чистит BOM, CRLF, пустые строки и хвостовые пробелы. |
| `tui` | *(нет)* | Запустить интерактивное консольное меню. |

*(Скрытые алиасы обратной совместимости для `build`: `--no-whisper`, `--asr-cmd`, `--asr-batch-cmd`, `--asr-url`.)*

### Примеры запуска

```powershell
# 1. Разведка папки игры и сборка каркаса словаря без нейросети
python tools/dict_tool.py probe "C:\Games\MyGame"
python tools/dict_tool.py build "D:\ExtractedAudio" "C:\Games\MyGame\retrocc\lang\ru" --asr none

# 2. Валидация и автопочинка BOM/CRLF/пробелов в папке языка
python tools/dict_tool.py check "C:\Games\MyGame\retrocc\lang\ru" --fix
```

---

## 3. Подключение нейросетей (ASR) в `dict_tool.py` и постобработка

`dict_tool.py build` переводит каждый декодированный клип в **16 кГц моно signed 16-bit PCM** (цепочка PyAV → NumPy → чистый Python) и поддерживает 4 режима через флаг `--asr`:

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
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --model large-v3 --lang en --batch-size 8 --prompt "Garrett, Hammerites, Keepers"

# Внешний пофайловый CLI (например, whisper.cpp или свой скрипт)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --asr "whisper-cli.exe -m ggml-medium.bin -nt -f {wav}"

# Внешний пакетный CLI (загружает модель один раз на всю папку)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --asr "python my_asr_batch.py --dir {dir} --out {out}"

# Локальный OpenAI-совместимый HTTP ASR-сервер (faster-whisper-server, Speaches, vLLM)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\ru" --asr "http://127.0.0.1:8000/v1/audio/transcriptions" --model whisper-1 --lang en
```

### Памятка по постобработке после ASR
- **Чистка галлюцинаций:** `dict_tool.py` автоматически отбрасывает частые артефакты (`you`, `thank you`, `thanks for watching`, `bye`, `subtitles by`, `amara.org`, однобуквенный шум), но на коротких вздохах, криках и помехах модель всё равно может «додумать» слова — проверьте строки с короткой длительностью (`duration_sec < 1.0`).
- **Вздохи, шаги и шумы:** уберите или переведите шаги игрока, кашель, взмахи оружием и зацикленный эмбиент (`*lp`) в лаконичные `[CC]`-ремарки (`speaker = CC`, `priority = 1`).
- **Спикеры и приоритеты:** сверьте `speakers.tsv` (имена и цвета) и расставьте приоритеты (`8–10` сюжет, `5–7` NPC, `2` враги) перед финальной валидацией.

---

## 4. `tools/align_srt.py` — тайминги `.srt` и VAD-привязка

**Назначение:** сдвигает тайминги, нормализует длительность показа (по `subtitles.tsv` или скорости чтения CPS), устраняет наложения реплик и умеет привязывать старт реплик к началу речи по энергетическому VAD.

**Зависимости:** стандартная библиотека Python для `.srt`/`.wav`; для `--media` с видео/сжатым аудио (`.bik`, `.mp4`, `.avi`, `.ogg`, `.wmv`) требуется `ffmpeg` в `PATH`.

**Вход и выход:** принимает один `.srt` или папку с `.srt` (рекурсивно); перезаписывает файлы на месте (если не задан `--dry-run`).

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
python tools/align_srt.py "<game_dir>\retrocc\lang\ru\movies" --media "<game_dir>\movies" --cps 16 --dry-run

# Сдвиг одного .srt файла на +350 мс с записью на диск
python tools/align_srt.py "<game_dir>\retrocc\lang\ru\movies\intro.srt" --offset-ms 350
```

---

## 5. `tools/fingerprint_audio.py` — 64-битные аудио-отпечатки

**Назначение:** вычисляет 64-битный перцептивный Goertzel-отпечаток звука (бит-в-бит совпадает с `src/core/subs/fingerprint.cpp` на сыром PCM), чтобы субтитры срабатывали даже после ресемплинга или перекодирования. Примечание: `dict_tool.py build` уже заполняет 9-ю колонку `fingerprint` автоматически; отдельный `fingerprint_audio.py` нужен для генерации sidecar-файла `fingerprints.tsv` к 8-колоночным словарям (например, созданным через `scripts/thief_gold/index_snd_crf.py`).

**Зависимости:** `.wav` читается нативно (`wave`); для `.ogg`, `.mp3`, `.flac` требуется `av` (PyAV).

**Вход и выход:** одиночный аудиофайл, папка или архив `.crf`/`.zip`. Печатает `<stem>\t<hex64>` в консоль либо пишет 2-колоночный `fingerprints.tsv` (`sfx_define\tfingerprint`) при указании `--out`.

### Примеры запуска

```powershell
# Генерация sidecar-файла fingerprints.tsv из папки или .crf-архива
python tools/fingerprint_audio.py "C:\Games\Thief Gold\RES\snd.crf" --out "<game_dir>\retrocc\lang\ru\fingerprints.tsv"

# Проверка одного WAV-файла
python tools/fingerprint_audio.py "D:\Sounds\intro.wav"
```

---

## 6. `tools/validate_tsv.py` — валидатор словарей

**Назначение:** строгая предрелизная проверка `subtitles.tsv`: кодировка UTF-8, 8 или 9 колонок через Tab, валидный и уникальный 8-символьный hex `crc32_u8` (или `-`/`0` при наличии `sfx_id`/`sfx_define`), уникальность `sfx_define`, непустой `speaker` (и наличие в `speakers.tsv` при `--speakers`), `duration_sec > 0`, целочисленный `priority`, непустая 8-я колонка (`text_ru`) и валидный 16-символьный hex `fingerprint` в 9-й колонке.

**Зависимости:** только стандартная библиотека Python.

### Пример запуска

```powershell
python tools/validate_tsv.py "<game_dir>\retrocc\lang\ru\subtitles.tsv" --speakers "<game_dir>\retrocc\lang\ru\speakers.tsv"
```

---

## 7. `tools/package_release.py` — упаковка релизного `.zip`

**Назначение:** собирает готовый архив релиза: прокси-DLL в корень `.zip`, все файлы из `<game_dir>/retrocc/` (кроме `*.log`), а также `README.md`, `CHANGELOG.md` и `VERSION` в `retrocc/`.

**Зависимости:** только стандартная библиотека Python.

**Имя выходного архива:**
- `<out_dir>/<game>-v<pack>_RetroCC-v<engine>.zip`, если задан `--pack-version` или существует `<game_dir>/retrocc/PACK_VERSION`;
- `<out_dir>/RetroCC-v<engine>-<game>.zip` в остальных случаях.

| Флаг | По умолчанию | Описание |
| --- | --- | --- |
| `--game-dir` | *(обязат.)* | Папка игры, содержащая `retrocc/`. |
| `--game-name` | *(обязат.)* | Имя профиля/пака (например, `my_game`). |
| `--dll` | автопоиск | Явный путь к собранной прокси-DLL (например, `build_x86\winmm.dll`). Автопоиск проверяет `build_x64_<game>`, `build_x86_<game>`, `build_x64`, `build_x86` на наличие `version.dll`, `winmm.dll`, `dinput8.dll`. |
| `--pack-version` | `retrocc/PACK_VERSION` | Переопределить версию пака субтитров. |
| `--out-dir` | `<repo>/dist` | Папка назначения для `.zip`. |
| `--repo` | корень репо | Путь к корню репозитория RetroCC. |

### Пример запуска

```powershell
python tools/package_release.py --game-dir "C:\Games\MyGame" --game-name my_game --dll build_x86\version.dll --pack-version 1.0.0
```

---

## 8. `tools/check_isolation.py` — проверка изоляции слоёв

**Назначение:** автоматическая проверка архитектурного контракта: ищет запрещённые игровые токены (`blood_fs`, `thief_gold`, `manhunt`, `caleb`, `garrett`, `hl2`, `half-life`) в `src/core/` (`.hpp`, `.h`, `.cpp`) и перекрёстные ссылки между играми в `games/<game>/` (`.hpp`, `.h`, `.cpp`, `.txt`).

**Зависимости:** только стандартная библиотека Python.

### Пример запуска

```powershell
python -B tools/check_isolation.py
```

---

## 9. Вспомогательные модули (`tools/lib/`)

Внутренние модули для `tools/dict_tool.py` (не предназначены для прямого запуска):
- **`tools/lib/pe_probe.py`** — разбор PE32/PE32+ заголовков (статические и delay-load таблицы импорта + соседние `.dll`), определение прокси-DLL (`version.dll`, `winmm.dll`, `dinput8.dll`), рендер/аудио API и база подсказок по 40+ форматам игровых архивов (`.pak`, `.wad`, `.crf`, `.pk3`, `.bsa`, `.fsb`, `.bnk` и др.).
- **`tools/lib/tui.py`** — двуязычное (RU/EN) консольное меню со стрелками и прогресс-баром, вызываемое из `dict_tool.py` без аргументов или командой `tui`.

---

## 10. Игровые офлайн-скрипты (`scripts/<game>/`)

По правилам архитектуры офлайн-скрипты конкретных игр хранятся в `scripts/<game>/`, не смешиваясь ни с C++-профилями в `games/<game>/`, ни с универсальными утилитами в `tools/`.

Сейчас в репозитории:
- **`scripts/thief_gold/index_snd_crf.py`** (`--snd-crf <path> --out-dir <path>`, только stdlib) — декодирует IMA ADPCM WAV внутри `RES/snd.crf` Dark Engine (который стандартный `wave` не открывает), сопоставляет 40+ голосовых папок Thief Gold (`garrett`, `guard1`, `hammer1`, `haunts` и др.) с таблицей спикеров, цветов и приоритетов, генерируя `speakers.tsv` и `subtitles.tsv`.
- **`scripts/thief_gold/transcribe_thief.py`** (`--game-dir <path> --model large-v3 [--only-movies | --only-snd]`, требует `av`, `numpy`, `faster-whisper`) — транскрибирует речь из `RES/snd.crf` и ролики `MOVIES/*.AVI` с лор-подсказкой `THIEF_PROMPT`, размечает существ и эффекты как `[CC]` и отфильтровывает галлюцинации Whisper.

**Когда использовать `scripts/<game>/` вместо `tools/`:**
- Для всех новых игр начинайте с **`tools/dict_tool.py`** (он покрывает стандартные WAV/OGG/MP3/FLAC/ZIP/CRF/PK3 и любые ASR-бэкенды).
- Выносите скрипт в **`scripts/<game>/`** только тогда, когда у игры нестандартный кодек/архив (как IMA ADPCM в `snd.crf`), фиксированная карта папок-персонажей или специфическая пакетная обработка кат-сцен.
