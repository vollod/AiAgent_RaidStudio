# CppAgentPlugin — Этапы 1–8 (RAD Studio 13.2 Win64)

## 1. Целевая платформа: строго Win64 (не Win64x)
В RAD Studio 13.2 Florence 64-битная IDE (`bin64\bds.exe`) загружает design-time пакеты (`.bpl`), собранные платформой **Win64** (`bcc64`).
Платформа **Win64x** (`bcc64x`) не поддерживает сборку BPL-пакетов.

## 2. Сборка пакета
1. Распакуйте архив, например в `D:\CppAgentPlugin`.
2. Откройте `CppAgentPlugin.cbproj` в RAD Studio 13.2 (или запустите `build_win64.bat`).
3. Убедитесь в Project Manager:
   - Target Platform: **Windows 64-bit (Win64)** (не Win64x).
   - Build Configuration: **Debug**.
   - Requires: `rtl.bpi`, `vcl.bpi`, `xmlrtl.bpi`, `vclimg.bpi`, `vclx.bpi`, `vclactnband.bpi`, `vclwinx.bpi`, `designide.bpi`.
4. Нажмите **Build CppAgentPlugin** (предварительно выгрузите старый BPL или закройте тестовую IDE).

## 3. Безопасный запуск в изолированной ветке реестра
```
"C:\Program Files (x86)\Embarcadero\Studio\37.0\bin64\bds.exe" -rCppAgentTest
```

## 4. Возможности Этапов 7–8 (Strata, профили Fast/Deep, Diff и Web/GitHub)
1. **Профили моделей (Fast / Deep):** быстрое переключение между **Fast** (`127.0.0.1:1234`, `qwen3.5-9b-super-coder`, таймаут 300 с) и **Deep** (Strata `127.0.0.1:8080`, `Qwen4-35B-A3B-Compact.strata`, `reasoning_effort=high`, таймаут 600 с). В **Settings** кнопка **Test & Refresh** проверяет `/health` и подгружает `/v1/models`.
2. **Reasoning и `Show thinking`:** стриминг `delta.reasoning_content` и `<think>` отображается в индикаторе активности, а чекбокс **Show thinking** управляет видимостью мыслей.
3. **Поиск, `.dfm`/`.fmx`, Delphi и внешние папки:** `search_in_files` ищет по активному проекту (C++ `.cpp/.h/.hpp` и Delphi `.pas/.dpr/.dpk/.inc`), `read_file` читает проект (включая ANSI/Windows-1251 и UTF-8), полные пути и `.dfm`/`.fmx` (через `ObjectBinaryToText`, строго read-only), а `list_external_dir` и `search_external_dir` просматривают и ищут по внешним папкам (например, старым проектам Delphi для переноса на C++Builder, локальным SDK и склонированным репозиториям).
4. **Web & GitHub (Этап 8):** в режиме **Agent** при включённой опции **Enable Web Access (fetch_url, github_browse, search_web)** (по умолчанию выключена) доступны `github_browse` (дерево и файлы репозиториев по URL с опциональным GitHub Token), `fetch_url` (очистка HTML в текст, автоконверсия GitHub `/blob/`, SSRF-защита и обрезка до `16 000` символов) и `search_web`.
5. **Цветной Diff, Read-Only, Auto-Approve и `Ctx`:** построчный Diff «Было / Стало» перед **Apply Edit**, переключатели **Read-Only** и **Auto-Approve**, счётчик **Ctx: Xk/Yk** со сжатием истории, шорткаты `@file` / `@selection` и встроенная кнопка справки **`?`**.
