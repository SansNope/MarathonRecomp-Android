# MarathonRecomp-Android

MarathonRecomp-Android — неофициальный порт статической рекомпиляции *Sonic the Hedgehog* (2006) для Xbox 360. Код PowerPC и шейдеры Xenos перекомпилируются в C++ и SPIR-V. Игра работает нативно на Android через Vulkan. [Оригинальный проект MarathonRecomp](https://github.com/sonicnext-dev/MarathonRecomp)

[Скачать последний релиз](https://github.com/SansNope/MarathonRecomp-Android/releases/latest) · [English version](README.md) · [Инструкция по сборке](docs/android/BUILDING.ru.md) · [Сообщить о проблеме](https://github.com/SansNope/MarathonRecomp-Android/issues)

**Требования** · Android 10 (API 29) или новее, устройство ARM64 (`arm64-v8a`) с Vulkan и распакованные файлы из вашей законно приобретённой копии игры для Xbox 360.

## Последний релиз · v0.3.7

В v0.3.7 трассировка лучей Havok MOPP переведена на нативный ARM64-код, команды отрисовки отправляются более крупными пакетами, а рекомендации лаунчера учитывают CPU и GPU устройства. В разделе «Дополнительно» доступны три экспериментальных переключателя Vulkan, выключенных по умолчанию. Из оригинального MarathonRecomp перенесены поддержка двух упакованных 16-битных форматов DDS и улучшенная обработка повреждённых файлов игры и DLC. [Описание v0.3.7](docs/android/RELEASE-v0.3.7.md#русский) · [История релизов](https://github.com/SansNope/MarathonRecomp-Android/releases)

**Wave Ocean.** Если Тейлз не долетает после кольца при Unlocked FPS, выставьте 60 FPS на этом участке.

## Как играть

1. Скачайте APK с окончанием `-arm64-v8a.apk` из последнего релиза и установите его. [GitHub Releases](https://github.com/SansNope/MarathonRecomp-Android/releases/latest)
2. В приложении **Marathon Recompiled** откройте **Файлы игры → Установить игру / DLC (.zip / папка)**. Выберите распакованную папку игры для Xbox 360 с `default.xex` и `xenon/` или ZIP с этими файлами. Когда нужные файлы окажутся на месте, лаунчер покажет **Игра готова**.
3. Примените **Рекомендуемые настройки** и для первого запуска оставьте драйвер Vulkan на **Авто (рекомендуется)**. Нажмите **Запустить игру**.
4. Если подозреваете, что игровые файлы отсутствуют или повреждены, выберите **Файлы игры → Проверить целостность**. Лаунчер проверит базовую игру и установленные DLC.

## Совместимость и тестирование

Совместимость и производительность зависят от GPU и драйвера Vulkan. Игровая проверка финального APK v0.3.7 ещё впереди. В таблице приведены результаты предыдущих версий.

| Устройство | GPU | Что проверено в игре |
|---|---|---|
| POCO F5 | Adreno 725 | Wave Ocean проверен на v0.3.6 при 60 FPS и с настройкой Unlocked. В более ранних прогонах также проверяли хаб и Dusty Desert. |
| Infinix X6886 | Mali-G57 MC2 | Тестер подтвердил, что v0.3.4.1 вернула модель Соника в «Испытаниях актов» и окружение на уровне. |
| Pixel 7 Pro | Mali-G710 | Тестер дошёл до хаба и уровней на сборках v0.2.0. |
| realme RMX5090 | Adreno 830 | Тестер проверил хаб, уровень и возврат в игру из фона на v0.2.x. |

Замеры на прежних версиях и подробности по каждому устройству собраны в отдельном отчёте. [Отчёт о тестировании](docs/android/STATUS.ru.md)

## Что добавляет порт

- **Графика и драйверы.** Встроенные сборки Mesa Turnip для Adreno, импорт драйверов (`.so` или поддерживаемый `.zip`) и откат на системный драйвер. Экспериментальный режим для GPU вроде Mali и PowerVR при необходимости перекодирует BC-текстуры в ETC2/EAC. Можно менять масштаб рендера, качество теней мира и включать облегчённую графику.
- **Сенсорное управление.** Аналоговый левый стик, отдельная крестовина и редактор раскладки экранных кнопок.
- **Общая папка сохранений.** Прогресс и достижения можно хранить в общей папке `Android/media` для синхронизации через стороннее приложение. [Настройка общей папки](docs/android/RELEASE-v0.3.2.2.md#русский)
- **Опциональные игровые патчи.** Rail Switching, Improved Spindash и Improved Mach Speed включаются в меню **Options → Game Settings**. [Описание v0.3.2](docs/android/RELEASE-v0.3.2.md#русский) · [Описание v0.3.2.1](docs/android/RELEASE-v0.3.2.1.md#русский)
- **Рендер и диагностика.** Vulkan через Plume, дисковые кэши шейдерных конвейеров и перекодированных текстур, замеры FPS, времени CPU и GPU. [Технические заметки](docs/android/TECHNICAL.ru.md)

## Как сообщить о проблеме

Воспроизведите проблему и выберите в лаунчере **Дополнительно → Поделиться логом**. Приложите лог к обращению в этом репозитории. Укажите модель устройства, версию Android, версию приложения, драйвер Vulkan и шаги для воспроизведения. [Проблемы Android-порта](https://github.com/SansNope/MarathonRecomp-Android/issues)

## Сборка

Скрипты сборки рассчитаны на Windows 10/11 x64 с PowerShell, Android SDK, NDK 29, JDK 17, CMake, Ninja, LLVM (`clang-cl`) и MSVC Build Tools.

```powershell
git clone --recurse-submodules https://github.com/SansNope/MarathonRecomp-Android.git
cd MarathonRecomp-Android
copy android\local.paths.example.json android\local.paths.json   # затем укажите свои пути
# скопируйте default.xex, shader.arc и shader_lt.arc из своей игры в MarathonRecompLib\private\
.\android\scripts\Prepare-Dependencies.ps1
.\android\scripts\Build-All.ps1
```

Отладочный APK появится в `out\artifacts\`. [Полная инструкция по сборке](docs/android/BUILDING.ru.md)

## Структура репозитория

| Путь | Что там |
|---|---|
| `MarathonRecomp/`, `MarathonRecompLib/`, `thirdparty/`, `tools/` | Исходники MarathonRecomp с изменениями для Android (Android-код в основном в `MarathonRecomp/os/android/` и `MarathonRecomp/ui/touch_controls.*`). |
| `android-apk/` | Gradle-проект: лаунчер, игровая activity, провайдер файлов, иконка. |
| `android/scripts/` | Скрипты сборки (PowerShell). |
| `android/patches/` | Патчи Android для Plume, XenonRecomp и XenosRecomp. Их применяет `Prepare-Dependencies.ps1`. |
| `android/turnip-drivers/` | Встроенные драйверы Vulkan (готовые сборки Mesa Turnip, см. README и `SHA256SUMS`). |
| `android/vcpkg-triplets/` | Триплеты vcpkg для Android и для хоста с clang-cl. |
| `docs/android/` | Сборка, технические заметки, статус проверки. |
| `docs/MarathonRecomp-README.md` | Оригинальный README MarathonRecomp (авторы команды MarathonRecomp). |

## Info и благодарности

См. [INFO.md](INFO.md) — тот же текст, что в окне «Инфо» лаунчера, на русском и английском — и [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

MarathonRecomp создан командой [sonicnext-dev](https://github.com/sonicnext-dev) и участниками; см. [docs/MarathonRecomp-README.md](docs/MarathonRecomp-README.md). Сенсорное управление, лаунчер, загрузчик драйверов и код хранилища взяты из [UnleashedRecomp-Android](https://github.com/SansNope/UnleashedRecomp-Android).

## Лицензия

MarathonRecomp распространяется по лицензии GNU General Public License v3.0 ([COPYING](COPYING)); порт на Android — по той же лицензии. Сторонние компоненты сохраняют свои лицензии ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). *Sonic the Hedgehog* — товарный знак SEGA; игровых материалов в репозитории нет.
