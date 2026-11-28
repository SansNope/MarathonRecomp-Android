# MarathonRecomp-Android v0.3.6

This release focuses on host CPU overhead, archive decompression, render command batching, and stability fixes, alongside an opt-in launcher switch for `2+6` SoCs.

### Performance and CPU

- **Guest buffer uploads (`fast_buffer_uploads.disabled`):** dynamic vertex/index byte-swapping uses ARM64 NEON SIMD (`vrev32q_u8` / `vrev16q_u8`), staged CPU buffers reuse a bounded pool on Mali, and dynamic uploads copy directly into the render thread's ring buffer. On POCO F5, `UnlockBuffer` dropped from 5.4–7.9% of guest thread CPU samples in v0.3.5 to 1.1–5.0% in gameplay.
- **Native zlib `inflate_fast` (`native_inflate_fast.disabled`):** replaced the recompiled PowerPC loop in `sub_826DD850` with a bit-exact native ARM64/C++ implementation matching all zlib stream, circular-window, and error paths. On POCO F5, `sub_826DD850` dropped from 10.9% to 6.7% in the initial 20-second profile.
- **Kernel event wakeups (`fast_kernel_events.disabled`):** tracked active waiters on `Event` and `KeWaitForMultipleObjects` so signalling avoids idle `futex_wake` syscalls, and fixed a spurious CAS wake race in `Event::Wait`.
- **Render queue batching (`render_queue_batching.disabled`):** batched consecutive present-thread state setters under strict global FIFO ordering with `GetDepthStencil` synchronization and loading-screen fallback.
- **CSD UI lookup & ETC2 cache reads (`fast_csd_lookup.disabled`, `texture_cache_direct_read.disabled`):** replaced `FindCsdModifier` locking/tree search with a compact flat hash map, added a null/bounds guard in `sub_82617570`, and allowed batch Mali ETC2/EAC texture cache loads to verify hashes directly in cacheable RAM.
- **Opt-in `2+6` thread affinity switch (`thread_affinity_big_critical.enabled`):** added a toggle under **Advanced → Pin main and render threads to big cores on 2+6 SoCs (experimental)** for Helio G99 / Unisoc T606-class devices (off by default).

### Bug fixes and upstream changes

- Retained in-flight staging buffers and latched copy-queue errors safely when a DDS upload fence times out in `LoadTexture` / `FlushDdsCopyBatchLocked`.
- Pruned exited loading/worker TIDs in `ADPF::Session::UpdateThreads` before locking `MaxSessionThreads`, keeping ADPF active across presenting-thread transitions.
- Backported upstream shadow-map render target caching across `Video::Resize` (preserving `stdx::map` RB-tree nil sentinels, `csm_target_cache.disabled`) and swapchain/loading-screen resize guards. [Original MarathonRecomp #471](https://github.com/sonicnext-dev/MarathonRecomp/pull/471) · [#472](https://github.com/sonicnext-dev/MarathonRecomp/pull/472)

Requires Android 10 or newer, ARM64 and Vulkan. Verified on POCO F5 (Adreno 725) across cold boot, level loading, stage transitions and gameplay (14,396 frames, no errors, redundant startup buffer resize eliminated). Mali and `2+6` affinity behavior require tester feedback on Mali devices. [Changes in v0.3.5.1 Hotfix](https://github.com/SansNope/MarathonRecomp-Android/releases/tag/v0.3.5.1) · [Full source diff](https://github.com/SansNope/MarathonRecomp-Android/compare/v0.3.5.1...v0.3.6) · [Report an issue](https://github.com/SansNope/MarathonRecomp-Android/issues)

---

## Русский

Этот выпуск снижает накладные расходы CPU на хосте и распаковке архивов, добавляет пакетирование команд рендера, исправляет ряд ошибок синхронизации и выносит в лаунчер переключатель привязки потоков для чипов `2+6`.

### Производительность и CPU

- **Загрузка гостевых буферов (`fast_buffer_uploads.disabled`):** перестановка байтов для динамических вершин и индексов использует ARM64 NEON (`vrev32q_u8` / `vrev16q_u8`), для CPU staging-буферов на Mali добавлен ограниченный пул, а копирование перенесено в кольцевой аллокатор потока рендера. На POCO F5 доля `UnlockBuffer` в профиле снизилась с 5,4–7,9% до 1,1–5,0%.
- **Нативный `inflate_fast` (`native_inflate_fast.disabled`):** перекомпилированная функция `sub_826DD850` заменена на побитово точную нативную реализацию zlib 1.2.x. В первых 20 секундах работы на POCO F5 её доля в профиле снизилась с 10,9% до 6,7%.
- **События ядра (`fast_kernel_events.disabled`):** добавлены счётчики активных ожидающих в `Event` и `KeWaitForMultipleObjects` против холостых `futex_wake` и исправлена гонка с ложным отказом CAS в `Event::Wait`.
- **Пакетная отправка команд рендера (`render_queue_batching.disabled`):** одиночные команды состояния на потоке представления объединяются в пакеты при сохранении строгого глобального порядка FIFO и синхронного `GetDepthStencil`.
- **Быстрый поиск CSD и прямое чтение кэша ETC2 (`fast_csd_lookup.disabled`, `texture_cache_direct_read.disabled`):** `FindCsdModifier` переведён на плоскую предвычисленную таблицу, в `sub_82617570` добавлена проверка границ/нуля для `s_languages`, а пакетная загрузка текстур Mali читает кэш напрямую в кэшируемую RAM.
- **Переключатель ядер для чипов `2+6` (`thread_affinity_big_critical.enabled`):** в лаунчер добавлен пункт **«Дополнительно → Главный поток и рендер на быстрых ядрах для чипов 2+6 (эксперимент)»** (по умолчанию выключен).

### Исправления и переносы из апстрима

- Добавлена безопасная защёлка и удержание незавершённых staging-буферов при таймауте fence в `LoadTexture` / `FlushDdsCopyBatchLocked`.
- В `ADPF::Session::UpdateThreads` завершённые потоки загрузки отфильтровываются до фиксации `MaxSessionThreads`, чтобы ADPF продолжала работать при смене представляющего потока.
- Из оригинального MarathonRecomp перенесены кэширование карты теней `csm` при `Video::Resize` (включая исправление nil-сентинела в `stdx::map`, маркер `csm_target_cache.disabled`) и защита от лишних/гоночных пересозданий буферов. [MarathonRecomp #471](https://github.com/sonicnext-dev/MarathonRecomp/pull/471) · [#472](https://github.com/sonicnext-dev/MarathonRecomp/pull/472)

Требуются Android 10 или новее, ARM64 и Vulkan. Сборка проверена на POCO F5 (Adreno 725): холодный старт, загрузки, смена уровней и игровой процесс без ошибок (14 396 кадров, лишний стартовый ресайз буферов устранён). Прямое чтение кэша ETC2 и режим ядер `2+6` требуют отзывов тестеров на устройствах Mali. [Изменения v0.3.5.1 Hotfix](https://github.com/SansNope/MarathonRecomp-Android/releases/tag/v0.3.5.1) · [Полный список изменений](https://github.com/SansNope/MarathonRecomp-Android/compare/v0.3.5.1...v0.3.6) · [Сообщить о проблеме](https://github.com/SansNope/MarathonRecomp-Android/issues)

Подготовлено при участии OpenAI Codex и Gemini. Thanks to the MarathonRecomp contributors and Android testers.
