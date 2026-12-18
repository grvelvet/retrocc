# RetroCC Porting Guide / Руководство по портированию

*Language / Язык: **[English](#english)** | **[Русский](#русский)***

<a id="english"></a>

RetroCC is designed as a modular overlay: `src/core/` is game-agnostic and communicates via events (`AudioEvent`, `MediaEvent`, `DocumentEvent`, `UiTextEvent`). Porting to a new game involves three layers: proxy loading, sensors (audio/text/video), and the render backend.

### Two Ways to Add a Game
- **Zero-C++ (standard OpenAL / DirectSound / Miles / XAudio2 / WaveOut + video):** copy `games/_template/` to `games/<game>/`, declare `PROXY` and `HOOKS` in `CMakeLists.txt` without `SOURCES` (automatically links `generic_profile.cpp`), and configure `[Profile]` + visual theme in `assets/retrocc/profile.ini`.
- **Hybrid profile (C++ + `profile.ini`):** when custom memory hooks or `OverlayHooks` geometry are required, add `game_profile.cpp` / custom sensors via `SOURCES` while keeping styling in `profile.ini`.

---

## 1. Finding Audio & Matching Subtitles (CRC32, `sfx_id`, `resource_name`)

### Runtime Discovery (No Archive Extraction Needed)
1. Enable **`Log Unmatched Audio`** in the **`F8`** menu (or `log_unmatched_crc = 1` in `config.ini`).
2. Trigger sounds in-game and read the **`CRC32 Log`** tab in **`F8`** or `retrocc.log`:
   ```
   audio: unmatched crc=0x1234abcd rel=false dist=0
   ```
3. Add entries to `lang/<lang>/subtitles.tsv` and press **`F10`** to hot-reload.

### Multi-Mode Audio Matching
Because different engines resample, convert `u8 <-> s16`, or decode compressed audio differently, `Dictionary::find_sound(const AudioEvent&)` uses a two-level lookup:
1. **Level 1 (exact):** `crc32` (raw PCM hash) → `sfx_id` (numeric engine ID) → `resource_name` (case-insensitive / stem match against `sfx_define`).
2. **Level 2 (perceptual fallback):** `audio_fp` (64-bit Goertzel-band fingerprint via `std::popcount <= 8`, generated with `tools/fingerprint_audio.py` into the optional 9th `fingerprint` column or `fingerprints.tsv`).

### Audio Pitfalls
- **OpenAL DLL names & preloading:** `OpenALSensor` (`src/backends/hooks/openal/openal_sensor.cpp`) checks game-local `OpenAL32.dll` / `soft_oal.dll` first, then `wrap_oal.dll` / global `OpenAL32.dll` (and preloads before hooking when `Options::preload = true`), or loads a custom DLL via `OpenALSensor::Options::dll_name`.
- **DirectSound / Miles / XAudio2:** `DirectSoundSensor` tracks `DuplicateSoundBuffer`, 3D `IDirectSound3DBuffer`/`Listener` coordinates, and falls back to `GetVolume`/`GetPan` for software 3D mixers; `MilesSensor` hooks `mss32.dll`; `XAudio2Sensor` supports `2.7`–`2.9`.
- **Engine-level name fallback:** If a game plays compressed audio whose runtime PCM differs or needs name resolution from engine structs, register `host.subs.set_fallback_resolver(...)` so misses cleanly resolve via `resource_name`.
- **Stereo vs Mono:** By default `OpenALSensor` treats mono buffers as SFX and `STEREO16` as streaming music/cutscenes (`MediaEvent::SyncAudio`). Pass `Options{.capture_stereo_sfx = true}` for games with stereo voice lines.
- **Distance units:** Tune `max_distance` in `config.ini` (or `profile.ini`) to match the engine's world units (`0` disables distance culling).

---

## 2. Reading Time (TTL), Priorities, Cooldowns & `[CC]` Captions

### Display Duration & Animation (`dictionary.cpp`, `subtitle_manager.cpp`)
- Subtitle TTL is computed from `duration_sec` and text length:
  $$\text{TTL} = \text{clamp}(\max(\text{duration_sec} \times 1000 + \text{tail_ms},\; \text{utf8_chars} \times 50),\; 1500,\; 30000)\text{ ms}$$
  (`tail_ms = 1200` by default in `[Subtitles]`). A new line from the same non-`CC` speaker fades out the previous one.
- Fade-in: `130` ms; fade-out: `320` ms. HUD pickup toasts: `2600` ms, up to `3` lines, `350` ms frame deduplication.

### Queue & Eviction
- Up to `5` simultaneous lines (`kMaxLines = 5`). When full, the line with the lowest `priority` is evicted if `victim->priority <= priority`; otherwise the lower-priority incoming line is dropped.

### Anti-Spam Cooldowns
- **Hero / Boss lines (`priority >= 8`):** different lines are never blocked; identical `crc32` / `sfx_id` is throttled to `2.0` s (`kVoiceCrcCooldown = 2000` ms). Re-triggering a visible line refreshes its `expires`.
- **Announcer (`priority == 3` or `speaker == Announcer`):** `10.0` s cooldown.
- **Looping/ambient NPC speech (`priority == 4`):** `30.0` s cooldown (barkers, radios, PA).
- **Mid-priority NPCs (`5 <= priority <= 7`):** `6.0` s cooldown.
- **Enemy barks (`priority == 2`) & `[CC]` (`priority == 1`):** `3.5` s cooldown on **identical text** (`kCombatTextCooldown = 3500` ms), plus a `2.5` s per-speaker rate limit at `priority == 2`.
- **Directional `[CC]` arrows (`◄` / `►`):** When `enable_directional_cc = 1`, spatial `[CC]` cues with `|pan| >= 0.35` automatically get `◄ ` or ` ►`.

---

## 3. Styling, Fonts & `OverlayHooks` (`overlay_ui.cpp`, `banner_renderer.cpp`)

- **`retro` style (`F8` -> `Retro Pixelation`):** Rasterized at `kRetroBasePx = 14.0` px (`Oversample = 1`, `PixelSnapH = true`, `RasterizerMultiply = 1.42`), integer-scaled (`clamp(round((screen_h / 1080) * 2 * font_scale), 1, 6)`), rendered with `Nearest` texture filtering (supported on DX11, DX9, and OpenGL) and a two-tone glyph gradient.
- **`modern` style (default):** Smooth serif (`clamp(round(screen_h * 0.0265 * font_scale), 16, 68)` px) with outline and drop shadow.
- **Glyph ranges (`kGlyphRanges`):** Basic Latin + Latin-1 (`0x0020–0x00FF`), Cyrillic (`0x0400–0x052F`), punctuation (`0x2010–0x203A`), and `№` (`0x2116`). Use `custom_font` in `config.ini` for any custom `.ttf`.

---

## 4. Hardcoded Text, Textures, Cutscenes & Dictionaries

- **Strings inside `.exe` / `.dll`:** Locate strings in `.rdata` via `strings` / Ghidra / IDA / x64dbg, hook the HUD/text draw function with `SafetyHook`, emit `UiTextEvent`, and translate via `lang/<lang>/ui.tsv`.
- **Text baked into textures:** Hook the pickup/document event or texture ID and emit `HudLine` or `DocumentEvent` (`lang/<lang>/docs.tsv`).
- **Cutscenes (`.bik`, `.smk`, `.ogv`, `.mp4`, `.avi`):** Emit `MediaEvent::Open` / `SyncAudio` / `Close`; `SrtPlayer` loads `lang/<lang>/movies/<name>.srt` and resolves `Speaker:` prefixes dynamically via `speakers.tsv`.
- **TSV header rule:** `subtitles.tsv` (8 cols), `ui.tsv` (2 cols), and `docs.tsv` (4 cols) **always skip line 1** as a header. `speakers.tsv` (`speaker_id \t display_label \t #RRGGBB`) skips `#` comments and `speaker_id\t`.

---

## 5. Render Backends & Proxy DLLs

- `RETROCC_RENDER=auto` bundles **DX11 + DX9 + DX8 + OpenGL 3.2+ + Vulkan** into one proxy DLL and claims the active API atomically on the first rendered frame.
- Standalone builds: `-DRETROCC_RENDER=dx11|dx9|dx8|gl|vulkan`.
- Proxy templates under `src/backends/proxy/`: `version_dll/`, `dinput8_dll/`, `winmm_dll/`.
- **Profile setup:** declare `retrocc_add_game_dll(...)` in `games/<game>/CMakeLists.txt` and ship `assets/retrocc/profile.ini` (Zero-C++ via `generic_profile.cpp`, or add `game_profile.cpp` to `SOURCES` for custom memory hooks).

### Runtime Directory Layout (`<game_dir>/retrocc/`)

```text
<game_dir>/retrocc/
├── PACK_VERSION           # Optional subtitle pack version (shown in F8, retrocc.log, release zip)
├── profile.ini            # Optional game profile (layered before config.ini)
├── config.ini             # User configuration (auto-created on first launch)
└── lang/<lang>/           # e.g. en, ru, de (switchable in-game via F8)
    ├── subtitles.tsv      # Voice lines & [CC] matched by CRC32 / sfx_id / resource_name (+ opt. fingerprint)
    ├── fingerprints.tsv   # Optional 64-bit audio fingerprints (fallback for CRC32)
    ├── speakers.tsv       # Speaker display names & hex colors (speaker_id, display_label, #RRGGBB)
    ├── ui.tsv             # Localized HUD messages (optional)
    ├── docs.tsv           # Document/note overlay cards (optional)
    └── movies/*.srt       # Cutscene subtitles
```

---

## 6. Debugging Checklist

Check `<game_dir>/retrocc.log`:
1. **No log created:** The `.exe` does not import the chosen proxy DLL or `kTargetExe` in `ProfileHost::is_target_process()` did not match.
2. **Dictionary error:** Check UTF-8 encoding, 8 columns, and the header row in `subtitles.tsv`.
3. **Sensor init failed:** Game uses another audio API (`DirectSoundSensor` / `MilesSensor` / `XAudio2Sensor`) or a custom OpenAL DLL name.
4. **Audio plays, no subtitle:** Enable **`Log Unmatched Audio`** in **`F8`**; check `max_distance` or `capture_stereo_sfx`.
5. **Overlay not visible:** Check which render backend hooked in `retrocc.log` (DX12 games are not yet supported).

---

## 7. Subtitle & SFX Pack Quality Checklist (Pre-Release)

### 1. Database & Formats
- **TSV validation:** `python tools/validate_tsv.py "<lang>/subtitles.tsv" --speakers "<lang>/speakers.tsv"` reports `0 error(s)` for all languages; strict UTF-8, 8 tab-separated columns, no duplicate `CRC32` / `sfx_id`.
- **Vocal spam cleaned:** non-verbal sounds (coughs, sighs, grunts, chuckles) are removed or moved to `CC` at low priority so they never evict dialogue.
- **Routine player sounds excluded:** player footsteps, weapon swings, routine pickup sounds, and continuous ambient loops (`*lp` / `loop`) are omitted from SFX.

### 2. Clarity & Readability
- **Actionable SFX cues:** raw filenames and single-word stubs are replaced with concise 2–3 word actions (`[Door creaks]`, `[Mechanism clicks]`, `[Fuse hisses]`) in a consistent style.
- **Off-screen speakers labeled:** story monologues, PA/radio lines, and voices in the dark map cleanly to `speakers.tsv`.
- **Line lengths & HUD:** no line overflows the banner or overlaps key HUD elements.

### 3. Timings, Priorities & 3D Audio
- **Priority tiers (`SubtitleManager`):** story/bosses `8`–`10`, regular NPCs/guards `5`–`7`, announcer/ambient speech `3`–`4`, enemy combat barks `2`, `[CC]` (SFX) `1`.
- **SFX duration capped:** long echoing samples (gongs, horns, explosions) are capped in `duration_sec` to `2.5`–`3.0` s so they do not linger on screen.
- **Distance & anti-spam:** `max_distance` in `config.ini` is tuned to the game's world scale so distant enemies are not subtitled across the map.
- **Cutscenes & display changes:** `.srt` timings are synced, and fonts/borders survive `Alt+Tab` and resolution changes cleanly.

---

## 8. Modding & Build Tools (`tools/`)

- `tools/dict_tool.py` — all-in-one CLI/TUI for modders: `init`, `build` (archives + ASR), `check --fix`, `probe`.
- `tools/align_srt.py` — `.srt` timing normalization and VAD snapping.
- `tools/validate_tsv.py` — `subtitles.tsv` validator (8–9 columns, UTF-8, duplicate checks).
- `tools/fingerprint_audio.py` — 64-bit perceptual audio fingerprint generator.
- `tools/check_isolation.py` — verifies layer isolation between `src/core/` and `games/`.
- `tools/package_release.py` — packages a release `.zip` archive.

---

<a id="русский"></a>
RetroCC спроектирован как модульный оверлей: ядро (`src/core/`) не зависит от конкретной игры и общается с ней через события (`AudioEvent`, `MediaEvent`, `DocumentEvent`, `UiTextEvent`). При портировании на новую игру нужно адаптировать **три слоя**: прокси-загрузку, сенсоры (аудио/текст/видео) и рендер-бэкенд.

### Два способа подключить игру
- **Zero-C++ (для типовых игр на OpenAL / DirectSound / Miles / XAudio2 / WaveOut + видео):** скопируйте `games/_template/` в `games/<game>/`, укажите в `CMakeLists.txt` только `PROXY` и `HOOKS` без `SOURCES` (подключится общий `generic_profile.cpp`), а имя процесса, настройки роликов и визуальную тему задайте в `assets/retrocc/profile.ini` (секции `[Profile]`, `[Appearance]`, `[Banner]`).
- **Гибридный профиль (C++ + `profile.ini`):** если игре нужны нестандартные хуки в память (шрифты, нативные субтитры, кастомная геометрия `OverlayHooks`), добавьте свой сенсор и `game_profile.cpp` в `SOURCES`, оставив оформление в `profile.ini`.

Сводку практических правил («как надо и как не надо делать») см. в [BEST_PRACTICES.md](BEST_PRACTICES.md).

---

## 1. Как искать реплики, аудио и связывать их с субтитрами

### Вариант А: Через рантайм (без распаковки архивов)

Самый универсальный способ, работает даже если ресурсы зашифрованы или упакованы в проприетарный формат:

1. В `retrocc/config.ini` включите `log_unmatched_crc = 1`.
2. Пройдите нужный эпизод и откройте `retrocc.log`:

```text
   audio: unmatched crc=0x1234abcd rel=false dist=0
   ```

3. По таймингу в игре сопоставьте `crc32` с конкретной репликой и добавьте строку в `retrocc/lang/<lang>/subtitles.tsv`.

### Вариант Б: Статический разбор ресурсов (`.pak`, `.wad`, `.grp`, `.zip`, `.bsa`, `.rff`)

1. Извлеките аудиоресурсы (RAW PCM, WAV, OGG, ADPCM и т.д.).
2. **Важно:** движок игры перед отправкой в аудио-API часто декодирует или ресемплирует звук (например, `.ogg` -> `PCM16`, или 8-bit -> 16-bit). Поэтому `CRC32` в `subtitles.tsv` должен считаться **именно по тем PCM-байтам, которые попадают в перехваченный аудиобуфер** (`alBufferData`, `IDirectSoundBuffer::Unlock`, `IXAudio2SourceVoice::SubmitSourceBuffer` и т.д.).
3. Настройте порог дистанции `max_distance` в `retrocc/config.ini` под единицы координат конкретной игры (`1.0 = 1 м` во многих движках, в других могут использоваться произвольные мировые единицы; `0` отключает фильтр по дистанции).

### Подводные камни с аудио

* **Имя модуля OpenAL:** `OpenALSensor` (`src/backends/hooks/openal/openal_sensor.cpp`) по умолчанию находит и при `Options::preload = true` заранее подгружает локальный `OpenAL32.dll` / `soft_oal.dll` из папки игры или системный `wrap_oal.dll` (либо имя из `Options::dll_name`). Если игра использует статически слинкованный OpenAL или другое имя DLL — передайте его в `Options` или адаптируйте сенсор.
* **Стерео vs моно:** в `OpenALSensor` моно-буферы (`MONO8`/`MONO16`) идут как геймплейные SFX (`AudioEvent`), а стерео-потоки (`STEREO16`) — как музыка и видеоролики (`MediaEvent::SyncAudio`). В другой игре озвучка может быть в стерео — тогда нужно изменить фильтр формата в сенсоре.
* **Питч, ресемплинг и разные декодеры:** если игра меняет `AL_PITCH` при воспроизведении, сам PCM-буфер в `alBufferData` не меняется — `CRC32` остаётся стабильным. Но если движок ресемплирует/декодирует звук (`.ogg`/`.mp3`/ADPCM) иначе, чем статический индекс, используйте 64-битный аудио-отпечаток (`tools/fingerprint_audio.py` или `tools/dict_tool.py` -> 9-я колонка `fingerprint` в `subtitles.tsv` или `fingerprints.tsv`): `Dictionary::find_sound()` автоматически подберёт совпадение по расстоянию Хэмминга (`<= 8` бит).
* **DirectSound / Miles / XAudio2:** `DirectSoundSensor` поддерживает `DuplicateSoundBuffer`, 3D-позиционирование (`IDirectSound3DBuffer`/`Listener`) и фоллбэк на `GetVolume`/`GetPan` для программных 3D-микшеров; `MilesSensor` перехватывает `mss32.dll`; `XAudio2Sensor` поддерживает версии `2.7`–`2.9`.
* **Озвучка по таблице ID или резолверу в `.exe`:** если имена звуков и их привязки захардкожены в бинарнике, можно перехватить игровую функцию `PlaySound(...)` и передавать `sfx_id`/`resource_name`, либо подключить `host.subs.set_fallback_resolver(...)` для доразрешения промахов по CRC/отпечатку.

---

## 1.1. Время на прочтение (TTL), приоритеты, кулдауны и SFX-эффекты (`[CC]`)

### Время показа и анимация (`src/core/subs/dictionary.cpp`, `src/core/subs/subtitle_manager.cpp`)

* Для каждой записи `subtitles.tsv` время показа вычисляется из `duration_sec` и длины текста:
$$\\text{TTL} = \\text{clamp}(\\max(\\text{duration_sec} \\times 1000 + \\text{tail_ms},\\; \\text{utf8_chars} \\times 50),\\; 1500,\\; 30000)\\text{ мс}$$
По умолчанию `tail_ms = 1200` (настраивается в `[Subtitles]`), минимум показа — $1.5$ с, максимум — $30.0$ с. Новая реплика от того же говорящего (не `CC`) плавно гасит предыдущую (`fade-out`).
* Плавное появление (`fade-in`): $130$ мс; плавное затухание (`fade-out`): $320$ мс.
* HUD-уведомления о подборе (`push_hud`): длительность $2600$ мс, до $3$ строк сверху, защита от покадрового повтора ($350$ мс).

### Очередь и вытеснение

* Одновременно на экране отображается до $5$ строк (`kMaxLines = 5`).
* При заполнении очереди удаляется строка с минимальным `priority` (если её приоритет $\\le$ приоритета новой строки; иначе новая низкоприоритетная строка отбрасывается).

### Кулдауны (анти-спам)

* **Сюжетные/геройские реплики (`priority >= 8`):**

  * Разные реплики подряд не блокируются.
  * Повтор одного и того же `crc32` ограничен кулдауном $2.0$ с (`kVoiceCrcCooldown = 2000` мс).
  * Если уже видимая строка вызвана повторно позже кулдауна, её таймер `expires` продлевается.
* **Диктор / объявления (`priority == 3` или `speaker == Announcer`):**

  * Кулдаун на повтор текста: $10.0$ с (`expires` продлевается при повторе).
* **Фоновая/зацикленная речь (`priority == 4`):**

  * Кулдаун на повтор идентичного текста: $30.0$ с (зазывалы, радио, громкая связь).
* **Промежуточные NPC (`5 <= priority <= 7`):**

  * Кулдаун на повтор идентичного текста: $6.0$ с.
* **Боевые выкрики врагов (`priority == 2`) и контекстные SFX (`speaker == CC`, `priority == 1`):**

  * Кулдаун по **идентичному тексту `text_ru`**: $3.5$ с (`kCombatTextCooldown = 3500` мс) — разные `crc32` с одинаковым текстом не дублируются.
  * Ограничение частоты на говорящего при `priority == 2`: не чаще $1$ строки за $2.5$ с (так толпа врагов не забивает весь буфер).
  * Повторные вызовы фоновых звуков не продлевают таймер уже показанной строки.

### Рекомендации по SFX-эффектам (`[CC]`)

* Для тактически значимых звуков без речи (обнаружение врага, рык босса, сирена, звонок, тревога) используйте `speaker = CC`, `priority = 1`, пустой `text_en` и краткую ремарку в квадратных скобках `[...]` в `text_ru` (выводится курсивом без имени говорящего).
* Для сверхкоротких звуков ($0.3\\text{–}0.7$ с) в `subtitles.tsv` рекомендуется указывать `duration_sec >= 1.200` для наглядности таблицы (ядро в любом случае гарантирует минимум $1.5$ с).
* Не добавляйте в словарь одиночные выстрелы, шаги и частые удары — они перегружают экран без тактической пользы.

---

## 1.2. Оформление реплик и шрифты

Подробная настройка стилей (`retro` / `modern` в `F8`), цветов, позиционирования и `custom_font` описана в [THEMING.md](THEMING.md).

Коротко для портирования:
* Для `speaker != CC` при `show_speaker = 1` выводится имя говорящего цветом из `speakers.tsv`; сноски в скобках ` (Источник)` управляются `show_quote_sources`.
* Контекстные звуки (`speaker == CC`) выводятся курсивом без имени говорящего.
* Диапазоны глифов: Basic Latin + Latin-1 (`0x0020–0x00FF`), кириллица (`0x0400–0x052F`), пунктуация (`0x2010–0x203A`) и `№` (`0x2116`). По умолчанию используются системные шрифты Windows (`Palatino` / `Georgia` / `Arial`), либо свой `.ttf` через `custom_font` в `profile.ini` / `config.ini`.

---

## 2. Как искать захардкоженный текст, HUD и текстуры

### 1. Текст, зашитый в `.exe` / `.dll`

Во многих играх строки интерфейса, подбора предметов, субтитров или записок лежат прямо в секции `.rdata` исполняемого файла (UTF-8, UTF-16LE, Windows-1251 или CP437):

1. Просканируйте бинарник утилитой `strings` или откройте в **Ghidra / IDA / x64dbg**.
2. Найдите перекрёстные ссылки (XREFs) на строку (например, `"Picked up Key"`) — они приведут к функции вывода HUD-сообщения (`HudMessage`, `AddConsoleLine`, `DrawString`).
3. Поставьте хук (через `SafetyHook`) на эту функцию в своём `games/<game>/`:

   * передавайте перехваченную строку в `EventBus` как `UiTextEvent`;
   * переводите её через `retrocc/lang/<lang>/ui.tsv` (`ключ \\t перевод`);
   * если движок сам рендерит шрифт и не поддерживает кириллицу/UTF-8, может понадобиться патч таблицы глифов или подмена атласа.

### 2. Текст, запечённый в текстуры / спрайты / растровые шрифты

В играх 90-х и консольных портах надписи меню, таблички или HUD-иконки нередко хранятся как картинки (`.dds`, `.tga`, `.pcx`, `.png`, `.art`, `.lmp`):

* **Если это HUD-сообщение по событию (подбор предмета, секрет):** не пытайтесь распознавать картинку — перехватывайте сам факт события (звук подбора по `CRC32` или вызов игровой функции) и выводите `HudLine` / `SubtitleLine` через `OverlayUI`.
* **Если это записка/книга с запечённым текстом на текстуре:** перехватите привязку/загрузку текстуры (или её ID/хеш) и отправьте `DocumentEvent` в `DocManager` с текстом из `retrocc/lang/<lang>/docs.tsv`.

### 3. Видеоролики и кат-сцены (`.bik`, `.smk`, `.ogv`, `.mp4`, `.avi`)

1. Отследите открытие файла видео (`CreateFileW` или внутренний декодер) и отправляйте `MediaEvent::Open` с именем файла (без расширения) -> `SrtPlayer` автоматически подхватит `retrocc/lang/<lang>/movies/<name>.srt`.
2. Синхронизируйте таймер по аудиопотоку (`MediaEvent::SyncAudio`) и сбрасывайте субтитры при остановке (`MediaEvent::Close`).
3. В `.srt` поддерживаются префиксы говорящих (`Голос:`, `Диктор:`, `CC:`); строки без префикса по умолчанию относятся к `Announcer`.

### 4. Форматы словарей и правило первой строки (важно)

* **`subtitles.tsv` (8–9 столбцов, 9-й — опциональный `fingerprint`), `ui.tsv` (2 столбца: `key \\t localized_text`), `docs.tsv` (4 столбца: `doc_id \\t kind \\t title \\t text`):** первая строка файла **всегда** пропускается как заголовок. Если создать `ui.tsv` или `docs.tsv` без шапки, первая запись будет проигнорирована.
* **`fingerprints.tsv` (опционально, 2 столбца: `key \\t hex64_fp`):** привязывает 64-битные аудио-отпечатки к записям по `crc32` или `sfx_define` (первая строка — заголовок).
* **`speakers.tsv` (3 столбца: `speaker_id \\t display_label \\t #RRGGBB`):** пропускает пустые строки, `#`-комментарии и строку, начинающуюся с `speaker_id\\t`.

---

## 3. Рендер игры (`src/backends/render/`)

В `src/backends/render/` уже реализованы 5 графических бэкендов и режим автоопределения:
- **`auto/`** (`-DRETROCC_RENDER=auto`, по умолчанию) — объединяет **DX11 + DX9 + DX8 + OpenGL + Vulkan** в одной прокси-DLL и атомарно захватывает активный API (`claim_or_is_active`) с 400 мс лизом для переключения API на лету.
- **`dx11/`** — `IDXGISwapChain::Present` / `ResizeBuffers`, sRGB→UNORM RTV, сохранение RTV/DSV для совместимости со сторонними оверлеями.
- **`dx9/`** — `IDirect3DDevice9::EndScene` / `Reset`, проверка BackBuffer RT, переинициализация при смене устройства, POINT/LINEAR сэмплеры.
- **`dx8/`** — `IDirect3DDevice8::EndScene` / `Reset` с кэшированным `StateBlock` для старых Win32-игр.
- **`gl/`** — `wglSwapBuffers` + `gdi32!SwapBuffers`, GLSL 150, защита от `GL_FRAMEBUFFER_SRGB`, `GL_NEAREST` для `retro`, перепривязка `HWND`.
- **`vulkan/`** — `IMGUI_IMPL_VULKAN_NO_PROTOTYPES`, `vkQueuePresentKHR`, пересборка swapchain-пайплайна.

Само ядро (`src/core/ui/overlay_ui.cpp`, `banner_renderer.cpp`) не зависит от графического API и рисует через `ImGui::GetForegroundDrawList()` (для пиксельного стиля `retro` сэмплер переключается через `DrawCallback_SetSamplerNearest`). Для кастомных плашек и карточек документов профиль игры может подключить `OverlayHooks` (см. [docs/THEMING.md](THEMING.md)).

### Как добавить другой графический API (например, DX12)

Создайте бэкенд в `src/backends/render/<api>/` с контрактом `src/backends/render/render_backend.hpp`:

```cpp
struct Callbacks {
    std::function<void(ImGuiIO\&, unsigned int screen_height)> on_init_fonts;
    std::function<void()> on_frame;
};
```

Например, для **DirectX 12** нужно перехватить `IDXGISwapChain3::Present` + `ExecuteCommandLists` и подключить `imgui_impl_win32` + `imgui_impl_dx12`.

---

## 4. Выбор прокси-DLL и разрядности (`src/backends/proxy/`)

* **Разрядность (`x86` vs `x64`):** прокси-DLL и перехватчики должны собираться строго под архитектуру целевого `.exe`. Для оригинальных игр конца 90-х / 2000-х это почти всегда **x86 (Win32)**, тогда как для современных ремастеров — **x64**.
* **Выбор системной DLL:** доступны готовые прокси `version.dll` (`src/backends/proxy/version_dll/`), `winmm.dll` (`winmm_dll/`) и `dinput8.dll` (`dinput8_dll/`). Если целевая игра **не загружает их**, проверьте таблицу импорта (`dumpbin /imports game.exe` или `python tools/dict_tool.py probe`) и подготовьте прокси под одну из загружаемых системных библиотек:

  * `winmm.dll` (часто в играх 90-х/2000-х)
  * `dinput8.dll` / `dsound.dll`
  * `dxgi.dll` (DX11/DX12), `d3d9.dll` (DX9) или `opengl32.dll` (OpenGL)
* В `.def`-файле и `proxy.cpp` перенаправьте экспорты выбранной системной DLL на оригинал из `System32` (или `SysWOW64` для x86).

---

## 5. Структура нового игрового модуля (`games/<game>/`) и сборка

### Дерево рантайм-файлов (`<game_dir>/retrocc/`)

```text
<game_dir>/retrocc/
├── PACK_VERSION           # Опциональная версия пака субтитров (отображается в F8, логе и архиве)
├── profile.ini            # Опциональный профиль игры (загружается до config.ini)
├── config.ini             # Пользовательские настройки (создаётся автоматически при первом запуске)
└── lang/<lang>/           # Например: en, ru, de (переключается в меню F8)
    ├── subtitles.tsv      # Реплики и [CC] по CRC32 / sfx_id / resource_name (+ опц. fingerprint)
    ├── fingerprints.tsv   # Опциональные 64-битные аудио-отпечатки (фоллбэк к CRC32)
    ├── speakers.tsv       # Имена и цвета говорящих (speaker_id, display_label, #RRGGBB)
    ├── ui.tsv             # Локализация HUD-уведомлений (опционально)
    ├── docs.tsv           # Карточки документов/записок (опционально)
    └── movies/*.srt       # Субтитры видеороликов
```

### Минимальный состав директории `games/<game>/`

* `CMakeLists.txt` — декларация через `retrocc_add_game_dll(...)` (`PROXY` + `HOOKS`; без `SOURCES` используется `generic_profile.cpp`).
* `assets/retrocc/profile.ini` — манифест профиля (`[Profile]`) и визуальная тема игры (загружается до `config.ini`, legacy `preset.ini` поддерживается как fallback).
* `game_profile.cpp` *(опционально, для гибридных профилей)* — точка входа через `ProfileHost::run_dll_main(module, reason, kTargetExe, &init)`, кастомные сенсоры и `OverlayHooks`.
* `assets/retrocc/PACK_VERSION` *(опционально)* — версия пака субтитров (попадает в `retrocc.log`, заголовок `F8` и имя релизного `.zip`).
* `assets/retrocc/lang/<lang>/` — словари `subtitles.tsv`, `speakers.tsv`, при необходимости `ui.tsv`, `docs.tsv` и папка `movies/*.srt`.

### Типичный пайплайн запуска (в гибридном `game_profile.cpp`)

1. Передать `kTargetExe` в `ProfileHost::run_dll_main(...)`, чтобы не активировать хуки в лаунчерах или сторонних утилитах.
2. Задать профильные дефолты через `profile.ini` (или `h.mutable_game_preset()`), загрузить `retrocc/config.ini` (`init_config`) и инициализировать `retrocc.log`.
3. Вызвать `host.load_assets()`, добавить сенсоры в `host.sensors`, при необходимости задать `host.subs.set_fallback_resolver(...)` и вызвать `host.init_sensors()`.
4. Подключить рендер-бэкенд одной строкой `backends::render::install_host(host)`.

---

## 6. Чеклист отладки («почему субтитры не появились»)

Проверьте `<game_dir>/retrocc.log`:

1. **Лог вообще не создался** — игра не загружает выбранную прокси-DLL (нужна другая системная DLL из таблицы импорта), не совпадает разрядность (`x86` vs `x64`) или не совпало имя `.exe` в `kTargetExe`.
2. **Ошибка инициализации словаря** — проверьте наличие `retrocc/lang/<lang>/subtitles.tsv`, кодировку UTF-8 и 8 столбцов.
3. **`OpenALSensor init failed`** — игра не использует `OpenAL32.dll` (либо использует другое имя DLL, либо другой аудио-API).
4. **Звук играет, но субтитра нет** — включите `log_unmatched_crc = 1` и проверьте, появляется ли `audio: unmatched crc=0x...`; если в логе тишина, проверьте `max_distance` (попробуйте `0`) или формат буфера (моно vs стерео).
5. **Рендер не рисуется** — не сработал `backends::render::install` (игра использует неподдерживаемый API, например DX12, или специфический контекст).

---

## 7. Чеклист качества пакета субтитров и SFX (перед релизом)

### 1. База и форматы
- **Валидация таблиц:** `python tools/validate_tsv.py "<lang>/subtitles.tsv" --speakers "<lang>/speakers.tsv"` завершается с `0 error(s)` для каждого языка; UTF-8 без BOM-артефактов, ровно 8 колонок и без дублей `CRC32` / `sfx_id`.
- **Без речевого спама:** невербальные звуки (кашель, вздохи, кряхтение, смешки) убраны либо вынесены в `CC` с низким приоритетом, чтобы не вытеснять диалоги.
- **Без рутинных звуков игрока:** шаги самого игрока, взмахи оружием, мелкие UI/pickup-звуки и зацикленные эмбиент-сэмплы (`*lp` / `loop`) не включены в таблицу.

### 2. Смысл и читаемость
- **Конкретные SFX вместо заглушек:** вместо имён файлов и односложных меток используются короткие действия на 2–3 слова (`[Скрип двери]`, `[Щелчок механизма]`, `[Шипение фитиля]`) в едином стиле.
- **Говорящие за кадром:** сюжетные монологи, диктор, радио и голоса из темноты привязаны к `speakers.tsv`.
- **Длина строк и HUD:** текст не выходит за пределы плашки и не перекрывает важные элементы интерфейса.

### 3. Тайминги, приоритеты и 3D-звук
- **Разделение приоритетов (по логике `SubtitleManager`):** сюжетные реплики и боссы — `8`–`10`, обычные NPC и охрана — `5`–`7`, диктор и фоновая речь — `3`–`4`, боевые выкрики врагов — `2`, `[CC]` (SFX) — `1`.
- **Ограниченная длительность SFX:** длинные сэмплы с эхом (гонг, рог, взрыв) урезаны по `duration_sec` до `2.5`–`3.0` с, чтобы не задерживаться на экране.
- **Дистанция и анти-спам:** в `config.ini` задан адекватный `max_distance` под масштаб мира, чтобы не ловить реплики с другого конца карты.
- **Кат-сцены и режимы экрана:** `.srt` для видеороликов синхронизированы, а после `Alt+Tab` и смены разрешения оверлей и шрифты отображаются без артефактов.

---

## 8. Инструменты для моддеров и сборки (`tools/`)

- `tools/dict_tool.py` — CLI/TUI-комбайн: `init`, `build` (архивы + ASR), `check --fix`, `probe`.
- `tools/align_srt.py` — выравнивание и VAD-привязка таймингов `.srt`.
- `tools/validate_tsv.py` — валидатор словарей `subtitles.tsv` (8–9 колонок, UTF-8, дубли).
- `tools/fingerprint_audio.py` — генератор 64-битных аудио-отпечатков.
- `tools/check_isolation.py` — проверка изоляции слоёв `src/core/` и `games/`.
- `tools/package_release.py` — упаковщик релизного `.zip`-архива.


