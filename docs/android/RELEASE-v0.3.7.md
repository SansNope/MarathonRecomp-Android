# MarathonRecomp-Android v0.3.7

- **Lower CPU overhead.** Havok MOPP collision ray queries use a native ARM64 implementation. In two comparable POCO F5 profiling windows, MOPP accounted for 1.05% of the displayed guest CPU samples, down from 9.15% in v0.3.6-test4. The render thread now receives larger batches of draw commands.
- **Launcher hardware profiles.** Recommended settings account for the device’s GPU and CPU. The Advanced menu adds three opt-in Vulkan options for depth copies, D24S8, and color copies.
- **Upstream fixes.** Added support for two packed 16-bit DDS formats, improved handling of damaged game and DLC files, and updated the recompiler’s tail calls. [MarathonRecomp #466](https://github.com/sonicnext-dev/MarathonRecomp/pull/466) · [#441](https://github.com/sonicnext-dev/MarathonRecomp/pull/441) · [#505](https://github.com/sonicnext-dev/MarathonRecomp/pull/505)

If Tails falls short after a launch ring with Unlocked FPS, set the game to 60 FPS for that section.

---

## Русский

- **Меньше нагрузки на CPU.** Трассировка лучей Havok MOPP переведена на нативный ARM64-код. В двух сопоставимых окнах профайлера на POCO F5 доля MOPP среди показанных семплов CPU гостя снизилась с 9,15% в v0.3.6-test4 до 1,05%. Команды отрисовки отправляются потоку рендера более крупными пакетами.
- **Профили устройств в лаунчере.** Рекомендуемые настройки учитывают GPU и CPU устройства. В разделе «Дополнительно» появились три экспериментальных переключателя Vulkan для копирования глубины, формата D24S8 и копирования цвета. По умолчанию они выключены.
- **Переносы из оригинального MarathonRecomp.** Добавлена поддержка двух упакованных 16-битных форматов DDS, улучшена обработка повреждённых файлов игры и DLC, обновлены хвостовые вызовы в рекомпиляторе. [MarathonRecomp #466](https://github.com/sonicnext-dev/MarathonRecomp/pull/466) · [#441](https://github.com/sonicnext-dev/MarathonRecomp/pull/441) · [#505](https://github.com/sonicnext-dev/MarathonRecomp/pull/505)

Если Тейлз не долетает после кольца при Unlocked FPS, выставьте 60 FPS на этом участке.

[Полный список изменений / Full source diff](https://github.com/SansNope/MarathonRecomp-Android/compare/v0.3.6...v0.3.7) · [Сообщить о проблеме / Report an issue](https://github.com/SansNope/MarathonRecomp-Android/issues)

Подготовлено при участии OpenAI Codex и Gemini. Thanks to the MarathonRecomp contributors and Android testers.
