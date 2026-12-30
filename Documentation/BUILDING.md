# Building and installing

CMake downloads JUCE, the LAME MP3 encoder, the Signalsmith Stretch and Linear libraries, Neural Amp Modeler's engine and Eigen at pinned commits during the first configure. To build offline, add `-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE -DFETCHCONTENT_SOURCE_DIR_LAME=/path/to/lame -DFETCHCONTENT_SOURCE_DIR_STRETCH=/path/to/stretch -DFETCHCONTENT_SOURCE_DIR_STRETCH_LINEAR=/path/to/linear -DFETCHCONTENT_SOURCE_DIR_NAMCORE=/path/to/NeuralAmpModelerCore -DFETCHCONTENT_SOURCE_DIR_EIGEN=/path/to/eigen`.

## macOS

Needs Xcode and CMake 3.22 or newer.

```sh
cmake -B build -G Xcode "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
Installers/macOS/make-dmg.sh "build/StudioForgePro_artefacts/Release/581.app" 581.dmg
```

## Windows

Needs Visual Studio 2022 with the C++ workload, and CMake.

```bat
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" /DAppVersion=0.12.0 Installers\Windows\StudioForgePro.iss
```

The last line builds the installer and needs [Inno Setup 6](https://jrsoftware.org/isinfo.php). The `.exe` also runs on its own.

## Options

| Option | Default | Effect |
|---|---|---|
| `SF_ENABLE_ASIO` | `ON` | ASIO support on Windows; see [LICENSES.md](../LICENSES.md) |
| `SF_SANITIZER` | empty | `thread` or `address` on GCC and Clang |
| `SF_WARNINGS_AS_ERRORS` | `OFF` | Used by continuous integration |

Linux builds exist for automated testing only.

## First launch

The downloads aren't signed with a paid Apple or Microsoft certificate.

- **macOS:** drag the app to Applications and try to open it. Then go to System Settings > Privacy & Security and click **Open Anyway**. On older versions, Control-click the app and choose **Open**. Allow microphone access when asked, or recordings will be silent.
- **Windows:** if SmartScreen appears, click **More info**, then **Run anyway**.

The version number is set once, in `project(...)` at the top of `CMakeLists.txt`. The Windows installer is made with `ISCC /DAppVersion=<version> Installers\Windows\StudioForgePro.iss`.

With an Apple Developer ID, set `SIGN_IDENTITY` before running `make-dmg.sh`, then notarise the DMG with `xcrun notarytool`.

## Names in the source

The app was first called StudioForge Pro. Build targets, the session file extension (`.sforge`) and the format name inside session files keep that name, so existing sessions still open.
