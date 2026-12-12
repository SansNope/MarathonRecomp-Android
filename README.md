# MarathonRecomp-Android

MarathonRecomp-Android is an unofficial Android port of the static recompilation of *Sonic the Hedgehog* (2006) for Xbox 360. The PowerPC code and Xenos shaders are recompiled to C++ and SPIR-V, and the game runs natively on Android with Vulkan. [Original MarathonRecomp project](https://github.com/sonicnext-dev/MarathonRecomp)

[Download the latest release](https://github.com/SansNope/MarathonRecomp-Android/releases/latest) · [Русская версия](README.ru.md) · [Build guide](docs/android/BUILDING.md) · [Report an issue](https://github.com/SansNope/MarathonRecomp-Android/issues)

**Requirements** · Android 10 (API 29) or later, an ARM64 device (`arm64-v8a`) with Vulkan, and game files extracted from your own legally acquired Xbox 360 copy.

## Latest release · v0.3.8

If the game fails to start, try **Advanced → Safe graphics launch** for one session with the system driver. v0.3.8 also updates Vulkan checks when returning from the background, device recommendations and startup diagnostics. [v0.3.8 release notes](docs/android/RELEASE-v0.3.8.md) · [Release history](https://github.com/SansNope/MarathonRecomp-Android/releases)

**Wave Ocean workaround.** If Tails falls short after a launch ring with Unlocked FPS, set the game to 60 FPS for that section.

## Playing

1. Download and install the APK whose name ends in `-arm64-v8a.apk`. [Latest release](https://github.com/SansNope/MarathonRecomp-Android/releases/latest)
2. Open **Marathon Recompiled → Game files → Install game / DLC (.zip / folder)**. Select the extracted Xbox 360 game folder containing `default.xex` and `xenon/`, or a ZIP of those files. The launcher shows **Game ready** when the required files are in place.
3. Apply **Recommended settings** and leave the Vulkan driver on **Auto (recommended)** to start. Select **Launch game**.
4. If you suspect missing or damaged game data, run **Game files → Verify game files** to check the base game and installed DLC.

## Compatibility and testing

Compatibility and performance depend on the GPU and Vulkan driver. On a POCO F5 with Android 17 and Turnip, v0.3.8-test1 resumed twice after switching apps. Only the manifest changed in the final APK, which has not been tested on a device. The table covers earlier versions.

| Device | GPU | Gameplay checked |
|---|---|---|
| POCO F5 | Adreno 725 | Wave Ocean tested at 60 FPS and with Unlocked selected on v0.3.6. Earlier runs also covered the hub and Dusty Desert. |
| Infinix X6886 | Mali-G57 MC2 | A tester confirmed that v0.3.4.1 restored Sonic's model in Act Trial and the stage scenery. |
| Pixel 7 Pro | Mali-G710 | A tester reached the hub and stages on v0.2.0 development builds. |
| realme RMX5090 | Adreno 830 | A tester played the hub and a stage on v0.2.x and confirmed that the game resumed from the background. |

See device notes and measurements for earlier versions. [Test status](docs/android/STATUS.md)

## What the port adds

- **Graphics and drivers.** Bundled Mesa Turnip builds for Adreno, custom driver import (`.so` or supported `.zip`), and a system driver fallback. The experimental path for GPUs such as Mali and PowerVR converts BC textures to ETC2/EAC when needed. Graphics settings include render scale, low graphics, and world shadow quality.
- **Touch controls.** Analog left stick, separate D-pad, and a layout editor for on-screen controls.
- **Shared saves.** Store progress and achievements in the shared `Android/media` folder for use with sync apps. [Shared save setup](docs/android/RELEASE-v0.3.2.2.md)
- **Optional gameplay patches.** Enable Rail Switching, Improved Spindash, or Improved Mach Speed under **Options → Game Settings**. [v0.3.2 notes](docs/android/RELEASE-v0.3.2.md) · [v0.3.2.1 notes](docs/android/RELEASE-v0.3.2.1.md)
- **Android rendering and diagnostics.** Vulkan through Plume, disk caches for pipelines and converted textures, and optional FPS, CPU and GPU measurements. [Technical notes](docs/android/TECHNICAL.md)

## Reporting a problem

Reproduce the problem, then use **Advanced → Share log** in the launcher to export diagnostics. Attach the log to an issue in this repository and include the device model, Android version, app version, Vulkan driver and steps to reproduce. [Android issue tracker](https://github.com/SansNope/MarathonRecomp-Android/issues)

## Building

The build scripts use Windows 10/11 x64 with PowerShell, Android SDK, NDK 29, JDK 17, CMake, Ninja, LLVM (`clang-cl`) and the MSVC build tools.

```powershell
git clone --recurse-submodules https://github.com/SansNope/MarathonRecomp-Android.git
cd MarathonRecomp-Android
copy android\local.paths.example.json android\local.paths.json   # then edit the paths
# copy default.xex, shader.arc and shader_lt.arc from your game into MarathonRecompLib\private\
.\android\scripts\Prepare-Dependencies.ps1
.\android\scripts\Build-All.ps1
```

The debug APK is written to `out\artifacts\`. [Full build instructions](docs/android/BUILDING.md)

## Repository layout

| Path | Contents |
|---|---|
| `MarathonRecomp/`, `MarathonRecompLib/`, `thirdparty/`, `tools/` | MarathonRecomp sources with the Android changes (Android code mostly in `MarathonRecomp/os/android/` and `MarathonRecomp/ui/touch_controls.*`). |
| `android-apk/` | Gradle project: launcher, game activity, documents provider, icon. |
| `android/scripts/` | Build scripts (PowerShell). |
| `android/patches/` | Android patches for Plume, XenonRecomp and XenosRecomp, applied by `Prepare-Dependencies.ps1`. |
| `android/turnip-drivers/` | Bundled Vulkan drivers (prebuilt Mesa Turnip, see its README and `SHA256SUMS`). |
| `android/vcpkg-triplets/` | vcpkg triplets for Android and the clang-cl host. |
| `docs/android/` | Building, technical notes, test status. |
| `docs/MarathonRecomp-README.md` | The original MarathonRecomp README (credits of the MarathonRecomp team). |

## Info and credits

See [INFO.md](INFO.md) — the same text as the launcher's Info window, in English and Russian — and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

MarathonRecomp is made by the [sonicnext-dev](https://github.com/sonicnext-dev) team and contributors; see [docs/MarathonRecomp-README.md](docs/MarathonRecomp-README.md). The touch controls, launcher, driver loader and storage code come from [UnleashedRecomp-Android](https://github.com/SansNope/UnleashedRecomp-Android).

## License

MarathonRecomp is licensed under the GNU General Public License v3.0 ([COPYING](COPYING)); the Android port is distributed under the same license. Third-party components keep their own licenses ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). *Sonic the Hedgehog* is a trademark of SEGA; no game content is included in this repository.
