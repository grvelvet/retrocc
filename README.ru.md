<h1 align="center">RetroCC</h1>

<p align="center">
  <a href="README.md">English</a> | <strong>Русский</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/version-1.3.0-blue" alt="Version">
  <img src="https://img.shields.io/badge/C%2B%2B-23-00599C" alt="C++23">
  <img src="https://img.shields.io/badge/platform-Windows%20x86%20%2F%20x64-lightgrey" alt="Platform">
  <img src="https://img.shields.io/badge/license-MIT-green" alt="License: MIT">
</p>

Модульный C++23 движок оверлея субтитров и closed captions для классических PC-игр — **без модификации оригинальных ресурсов**.

- **Рендер-бэкенды (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (автодетект в рантайме).
- **Аудио- и медиа-хуки:** OpenAL (`OpenAL32.dll` / `soft_oal.dll` / `wrap_oal.dll`), DirectSound (`dsound.dll`), Miles (`mss32.dll`), XAudio2 (`2.8` / `2.9`), WaveOut (`winmm.dll`) и `.srt`-ролики (`MovieSubsSensor`).
- **Внутриигровой UI:** `F8` меню настроек (`Субтитры` / `Внешний вид` / `Диагностика звука`, темы `Game` / `Default` / `Custom`, `Ретро-стиль`), `F10` горячая перезагрузка.

## Документация

- [Поддерживаемые игры](docs/ru/GAMES.md) — референсные профили игр (в разработке) и заметки по установке/проблемам.
- [Быстрый старт](docs/ru/QUICKSTART.md) — пошаговый туториал за 10 минут до первой строки субтитров (Zero-C++).
- [Руководство по портированию](docs/ru/PORTING.md) — сборка из исходников, хуки аудио/текста/видео, форматы словарей, приоритеты и гибридные C++-профили.
- [Справочник инструментов](docs/ru/TOOLS.md) — CLI/TUI `dict_tool.py`, Whisper / внешний / HTTP ASR, выравнивание `.srt`, валидация TSV и упаковка релиза.
- [Настройка тем](docs/ru/THEMING.md) — полный справочник `config.ini` / `profile.ini`, кастомные шрифты и `OverlayHooks`.
- [История изменений](CHANGELOG.md) — список релизов (`VERSION`: `1.3.0`).

## Лицензия

Лицензия MIT — см. [LICENSE](LICENSE).
