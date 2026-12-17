# Сторонні компоненти

Код Arctic for Android у цьому репозиторії поширюється за LGPL-2.1 або новішою, крім файлів, похідних від компонентів нижче: вони зберігають ліцензію оригіналу.

| Компонент | Де | Ліцензія |
|---|---|---|
| [Wine 11.18](https://www.winehq.org) зі змінами Arctic і патчами GameNative | `windows.tar.gz` | LGPL-2.1+ |
| [ReactOS](https://reactos.org): `explorer`, `shell32`, `browseui`, `comctl32`, `shdocvw`, `shlwapi`, `uxtheme`, тема Mizu | `windows.tar.gz` | GPL-2.0+, LGPL-2.1+ |
| [Project Arctic](https://github.com/77450danik/project-arctic) | `windows.tar.gz` | LGPL-2.1+ |
| [FEX 2612.1](https://github.com/FEX-Emu/FEX) (`xtajit.dll`, `xtajit64.dll`) | `windows.tar.gz` | MIT |
| [Win11-icon-theme](https://github.com/yeyushengfan258/Win11-icon-theme) | `windows.tar.gz` | GPL-3.0 |
| FreeType, GnuTLS, Nettle, GMP, libidn2, libunistring, libiconv, Brotli, bzip2, libpng, zlib | `windows.tar.gz` | власні вільні ліцензії, GnuTLS і залежні: LGPL |
| Liberation, Carlito, Caladea, Inter, Open Sans, Source Sans, Quicksand | `windows.tar.gz` | OFL-1.1, Open Sans: Apache-2.0 або OFL-1.1 |
| [ungoogled-chromium 159.0.8154.58](https://github.com/ungoogled-software/ungoogled-chromium-windows), без змін | `chromium.tar.gz` | BSD-3-Clause та ліцензії Chromium |
| [uBlock Origin Lite 2026.1214.1444](https://github.com/uBlockOrigin/uBOL-home), без змін | `chromium.tar.gz` | GPL-3.0 |
| [scrcpy 5.0.1](https://github.com/Genymobile/scrcpy), сервер зі змінами `scrcpy/arctic.patch` | `scrcpy` | Apache-2.0 |
| adb, SDL3, FFmpeg, libusb | `scrcpy` | Apache-2.0, zlib, LGPL-2.1+, LGPL-2.1+ |
| [AndroidHiddenApiBypass 6.1](https://github.com/LSPosed/AndroidHiddenApiBypass) | `Arctic.apk` | Apache-2.0 |

Змінений код Wine і код ReactOS, з якого зібрано випуск, лежить у випуску поруч: `Arctic-for-Android-source.tar.xz`.

Windows є торговельною маркою Microsoft Corporation, Android, Chrome і Chromium: Google LLC. Проєкт не пов'язаний із Microsoft чи Google і не містить коду Windows.
