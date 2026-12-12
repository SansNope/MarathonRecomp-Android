# MarathonRecomp-Android v0.3.8

## English

- **If the game won't start**, try **Advanced → Safe graphics launch**. For one session the game uses the system Vulkan driver, low graphics, a 60 FPS cap and a scene scale of up to 50%. It skips the disk pipeline cache. Settings changed during that session are discarded on exit. Game progress saves as usual.
- **Returning to the game.** Vulkan rechecks the display format, presentation modes and image count when Android replaces the window. Driver startup counts as successful after Vulkan accepts the first frame for presentation.
- **Driver compatibility.** Recommended settings refine driver selection for Adreno 8xx and identification of older Mali GPUs. If GPU timing is unavailable, the log still reports CPU timing and FPS.
- **Troubleshooting.** Use **Advanced → Share log** after a problem. The log records startup milestones. On Android 11 and newer the report also includes the last game's exit reason when Android provides it. If a graphics submission or fence operation fails, the game logs the error and exits. Unsaved progress can be lost.

**Testing.** On a POCO F5 with Android 17 and Turnip, test1 resumed twice after switching apps. Only the manifest changed for the final APK. The final package was verified separately and has not been played on a device. Safe graphics launch and other GPU families still need testing.

If Tails falls short after a launch ring in Wave Ocean with Unlocked FPS, switch to 60 FPS for that section.

## Русский

- **Если игра не запускается**, попробуйте **Дополнительно → Безопасный запуск**. На один сеанс игра использует системный драйвер Vulkan, низкие настройки графики, лимит 60 FPS и масштаб сцены до 50%. Дисковый кэш графических конвейеров пропускается. Изменения настроек в этом сеансе не сохраняются. Игровой прогресс сохраняется как обычно.
- **Возврат в игру.** Когда Android заменяет окно, игра заново проверяет формат вывода, режимы показа и число изображений. Лаунчер считает запуск драйвера успешным, когда Vulkan принял первый кадр на показ.
- **Совместимость драйверов.** Уточнили выбор драйвера для Adreno 8xx и распознавание старых Mali в рекомендуемых настройках. Если измерения времени на GPU недоступны, в журнале остаются данные CPU и FPS.
- **Диагностика.** При проблемах выберите **Дополнительно → Поделиться логом**. Журнал теперь содержит этапы запуска. На Android 11 и новее в отчёт также попадает причина завершения последнего сеанса, если система её предоставила. При ошибке отправки графических команд или синхронизации через fence игра записывает ошибку и завершает работу. Несохранённый прогресс можно потерять.

**Проверка.** На POCO F5 с Android 17 и Turnip сборка test1 дважды успешно возобновила работу после сворачивания. В финальном APK изменился только манифест. Сам пакет прошёл проверку, в игру на нём ещё не играли. Безопасный запуск и другие семейства GPU ещё предстоит проверить.

Если Тейлз не долетает после кольца в Wave Ocean при Unlocked FPS, переключитесь на 60 FPS на этом участке.

## Backports from MarathonRecomp / Переносы из оригинального MarathonRecomp

- **Isaac Marovitz** · Text replacement lifetime (partial backport) and texture manager type / Срок жизни заменённого текста (частичный перенос) и тип менеджера текстур. [#518](https://github.com/sonicnext-dev/MarathonRecomp/pull/518) · [#544](https://github.com/sonicnext-dev/MarathonRecomp/pull/544)
- **squidbus** · Heap function boundaries and texture creation result / Границы функций управления памятью и возврат результата создания текстуры. [#535](https://github.com/sonicnext-dev/MarathonRecomp/pull/535) · [#536](https://github.com/sonicnext-dev/MarathonRecomp/pull/536) · [#539](https://github.com/sonicnext-dev/MarathonRecomp/pull/539)
- **squidbus** · Optional XenonRecomp vector precision changes, disabled in this APK / Опциональные изменения точности векторных операций XenonRecomp, выключены в этом APK. [#524](https://github.com/sonicnext-dev/MarathonRecomp/pull/524) · [#525](https://github.com/sonicnext-dev/MarathonRecomp/pull/525)

[Full source diff / Все изменения](https://github.com/SansNope/MarathonRecomp-Android/compare/v0.3.7...v0.3.8) · [Report an issue / Сообщить о проблеме](https://github.com/SansNope/MarathonRecomp-Android/issues)

Android port prepared with OpenAI Codex. Thanks to the MarathonRecomp contributors and Android testers.
