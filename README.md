# CppAgentPlugin — локальный AI-агент для RAD Studio 13.2 (C++Builder & Delphi, Win64)

![CppAgentPlugin в RAD Studio 13.2 (64-bit)](docs/screenshot.jpg)

**CppAgentPlugin** — это нативный Design-Time плагин (`.bpl`) для 64-битной IDE **Embarcadero RAD Studio 13.2 Florence** (`bin64\\bds.exe`), написанный строго на современном **C++17** (компилятор `bcc64`, без единой строки на Delphi/Pascal) с использованием VCL, RTL и Open Tools API (OTA).

> **Создано в Google AI Studio**  
> Весь код плагина, архитектура и документация полностью разработаны в **[Google AI Studio](https://aistudio.google.com/)** с использованием модели **Gemini (`models/gemini-4-hydrogen`)**.
**Создано с помощью AI**

* **Google AI Studio (`Gemini`):** проектирование архитектуры, генерация кода плагина на C++17 (VCL / Open Tools API) и документации.
* **Google Поиск (режим ИИ):** поэтапная постановка задач, архитектурные ревью, диагностика проблем с VCL/OTA и подготовка релиза.


---

## Основные возможности

### 1. Встраиваемое окно в IDE и адаптация к теме
- Нативное док-окно **C++ AI Agent** (`INTACustomDockableForm` + программный `TFrame` без `.dfm`), свободно прикрепляемое к любой части IDE (справа, снизу или как отдельное окно).
- Автоматическая синхронизация со светлой и тёмной темой RAD Studio через `IOTAIDEThemingServices`.
- Встроенная кнопка **`?`** в панели инструментов открывает краткую интерактивную справку по интерфейсу, горячим клавишам и модулям прямо внутри IDE.

### 2. Режимы `Chat` и `Agent` + профили `Fast` / `Deep`
- **Chat** — потоковый диалог с моделью (SSE streaming через `THTTPClient` + `TTask::Run` + `TThread::Queue`) без модификации файлов.
- **Agent** — автономный агентный цикл (OpenAI `tool_calls` + fallback на текстовые `<tool_call>`), который сам исследует проект, ищет символы, читает формы, предлагает точечные патчи и перепроверяет сборку.
- **Два профиля моделей (`Fast` / `Deep`):**
  - **Fast** — быстрая модель для повседневных правок и чата (по умолчанию `127.0.0.1:1234`, таймаут `300 с`).
  - **Deep** — тяжёлая reasoning-модель / **Strata** (по умолчанию `127.0.0.1:8080`, `Qwen4-35B-A3B-Compact.strata`, `reasoning_effort=high`, таймаут `600 с`).
- **Strata `reasoning_content` и `<think>`:** нативная поддержка поля `delta.reasoning_content` и параметра `reasoning_effort` (`none / low / medium / high`), счётчик размышлений в статус-баре и чекбокс **`Show thinking`** для сворачивания/раскрытия мыслей.
- **`Test & Refresh` в Settings:** проверка доступности сервера (`GET /health`) и автоматическая подгрузка списка моделей (`GET /v1/models`).

### 3. Встроенная работа в редакторе, шорткаты и `Fix Build`
- **`Alt+I` (Inline Edit):** вызов AI-генерации или рефакторинга прямо в активном редакторе кода вокруг курсора или выделенного фрагмента с превью **Diff** перед применением.
- **Шорткаты `@file` и `@selection`:** вставьте `@file` или `@selection` в поле запроса, чтобы автоматически приложить активный файл или выделенный блок кода.
- **`Fix Build` и `AI: Fix Error at Cursor`:** перехват окончания компиляции через `IOTACompileNotifier`, парсинг диагностики `bcc64`, `ilink64`, `dcc64`, `dcc32` и MSBuild, пункт контекстного меню редактора для исправления ошибки под курсором.

### 4. Безопасность, цветной Diff и управление контекстом
- **Цветной Diff «Было / Стало»:** перед применением правки в окне чата отображается построчный Diff, а на панели появляется подтверждение **`Apply Edit` / `Reject`**.
- **Откат по `Ctrl+Z`:** все правки в редакторе выполняются через `IOTAEditWriter` / `CreateUndoableWriter`.
- **`Read-Only` и `Auto-Approve`:** режим безопасной инспекции без записи на диск (`Read-Only`) или автоприменение правок с цветным Diff в логе (`Auto-Approve`).
- **Защита форм:** файлы `.dfm` и `.fmx` автоматически конвертируются через `ObjectBinaryToText` в режиме **строго read-only** — их перезапись заблокирована.
- **Индикатор контекста `Ctx: Xk/Yk` и Compaction:** оценка заполнения контекста с автоматическим и ручным сжатием старых `tool`-ответов.

### 5. Работа с проектами C++, Delphi и перенос Delphi → C++Builder
- Полная поддержка файлов **C++Builder** (`.cpp`, `.c`, `.h`, `.hpp`, `.inl`), **Delphi** (`.pas`, `.dpr`, `.dpk`, `.inc`, `.lpr`) и форм **VCL / FMX** (`.dfm`, `.fmx`).
- Умное чтение исходников с автоопределением кодировки **UTF-8 (с BOM и без)**, **UTF-16 LE** и **ANSI / Windows-1251** (важно для старых проектов Delphi 7 / 2007 с русскими комментариями).
- Внешний поиск **`list_external_dir`** и **`search_external_dir`**: можно открыть новый проект C++Builder (`.cbproj`) и указать агенту папку со старым проектом Delphi — агент найдёт классы, обработчики событий и свойства форм и перенесёт логику на современный C++17.

### 6. Web & GitHub-инструменты (опционально, по умолчанию выключены)
При включении `Enable Web Access` в **Settings** агенту становятся доступны read-only сетевые инструменты:
- **`github_browse`** — обзор структуры и чтение файлов любого публичного (или приватного с `GitHub Token`) репозитория по URL или `owner/repo`.
- **`fetch_url`** — загрузка веб-страниц и документации с очисткой HTML в читаемый текст, автоконверсией GitHub `/blob/` в raw, SSRF-защитой от локальных адресов и ограничением выдачи до `16 000` символов.
- **`search_web`** — поиск документации и решений через DuckDuckGo HTML.

---

## Архитектура проекта (что за что отвечает)

| Файл | Назначение |
| --- | --- |
| `CppAgentPlugin.cbproj` | Проект MSBuild Design-Time пакета BPL для платформы **Win64** (`bcc64`). |
| `CppAgentPlugin.cpp` | Точка входа BPL-пакета (`DllEntryPoint`). |
| `src/CppAgentReg.cpp` | Регистрация пакета и инициализация мастера (`Register`). |
| `src/CppAgentWizard.*` | Главный OTA-эксперт (`IOTAWizard`), пункт меню **Tools → C++ AI Agent** и хоткей **`Alt+I`** (`IOTAKeyboardBinding`). |
| `src/AgentDockableForm.*` | Док-форма IDE (`INTACustomDockableForm`), отложенная привязка `TFrame` без `.dfm` и отслеживание смены тем/состояний. |
| `src/AgentChatPanel.*` | Основной VCL-интерфейс панели чата, стриминг, `Show thinking`, Diff, счётчик контекста, профили и встроенная справка **`?`**. |
| `src/AgentSettings.*` | Хранение настроек в INI, профили `Fast` / `Deep`, диалог настроек и проверка `/health` + `/v1/models`. |
| `src/AgentLLMClient.*` | Асинхронный OpenAI-совместимый SSE-клиент (`THTTPClient`, `TTask::Run`, `TThread::Queue`), поддержка Strata `reasoning_content`. |
| `src/AutonomousAgent.*` | Автономный цикл агента, декларации инструментов, поиск/чтение проекта, Diff-подтверждения и асинхронный MSBuild. |
| `src/EditorHelper.*` | Работа с `IOTAEditReader` / `CreateUndoableWriter`, чтение `.dfm`/`.fmx` (`ObjectBinaryToText`), декодер UTF-8/Windows-1251, генератор построчного Diff. |
| `src/CompilerErrorFixer.*` | Перехватчик сборки (`IOTACompileNotifier`), парсер диагностики `bcc64` / `ilink64` / `dcc64` / `dcc32`, контекстное меню `AI: Fix Error at Cursor`. |
| `src/WebToolHelper.*` | Инструменты `github_browse`, `fetch_url`, `search_web`, `list_external_dir` и `search_external_dir`. |
| `build_win64.bat` | Скрипт командной строки для быстрой сборки пакета под **Win64**. |

---

## Сборка плагина (строго Win64, RAD Studio 13.2)

> **Важно:** 64-битная IDE RAD Studio 13.2 (`bin64\\bds.exe`) загружает Design-Time пакеты (`.bpl`), собранные платформой **Win64** (`bcc64`). Платформа **Win64x** (`bcc64x`) не поддерживает сборку пакетов `.bpl`.

1. Распакуйте архив, например в `D:\\CppAgentPlugin`.
2. Откройте `CppAgentPlugin.cbproj` в RAD Studio 13.2 (или запустите `build_win64.bat`).
3. Проверьте в **Project Manager**:
   - **Target Platform:** `Windows 64-bit (Win64)`
   - **Build Configuration:** `Debug` (или `Release`)
   - **Requires:** `rtl.bpi`, `vcl.bpi`, `xmlrtl.bpi`, `vclimg.bpi`, `vclx.bpi`, `vclactnband.bpi`, `vclwinx.bpi`, `designide.bpi`.
4. Закройте тестовую IDE (если пакет уже загружен) и выполните **Project → Build CppAgentPlugin**.
5. Результат сборки: `Win64\\Debug\\CppAgentPlugin.bpl`.

### Безопасный запуск и установка
Рекомендуется тестировать Design-Time пакет в изолированной ветке реестра IDE:
```bat
"C:\\Program Files (x86)\\Embarcadero\\Studio\\37.0\\bin64\\bds.exe" -rCppAgentTest
```
Внутри запущенной IDE:
1. Откройте **Component → Install Packages... → Add...** и выберите `Win64\\Debug\\CppAgentPlugin.bpl`.
2. Откройте панель через **Tools → C++ AI Agent** (или **View → Tool Windows → C++ AI Agent**).

---

## Использование

1. **Подключите локальную или сетевую LLM (OpenAI-совместимый API):**
   - Запустите LM Studio, Ollama, llama.cpp или Strata.
   - Нажмите **Settings**, выберите профиль **Fast** или **Deep**, укажите **Server URL** (например `http://127.0.0.1:1234/v1/chat/completions`), нажмите **Test & Refresh** и выберите модель.
2. **Обычный чат и контекст редактора:**
   - В режиме **Chat** пишите вопрос и нажимайте `Ctrl+Enter`.
   - Добавьте `@file` или `@selection`, чтобы автоматически передать модели код из активной вкладки.
   - В редакторе кода нажмите `Alt+I` для быстрой inline-правки вокруг курсора.
3. **Автономный агент и исправление ошибок:**
   - Переключите режим на **Agent** — модель сама прочитает нужные файлы проекта, предложит правку через цветной **Diff** и проверит компиляцию.
   - После неудачной сборки нажмите **Fix Build** (или ПКМ в редакторе → **AI: Fix Error at Cursor**).
4. **Перенос старого проекта Delphi в C++Builder:**
   - Откройте целевой `.cbproj` в IDE, перейдите в режим **Agent** и укажите путь к папке со старым Delphi-проектом — агент использует `list_external_dir`, `search_external_dir` и `read_file` (включая `.pas`, `.dfm`/`.fmx` в Windows-1251/UTF-8) и перенесёт модули в C++.
5. **Краткая справка прямо в плагине:**
   - Нажмите кнопку **`?`** в правом верхнем углу панели **C++ AI Agent** — откроется встроенная шпаргалка по всем кнопкам, шорткатам и модулям.
