# Compatibility

"Tested" means the automated tests ran there. No physical audio interface has been tested on any system yet.

| System | Processor | Automated tests | Hands-on with an interface |
|---|---|---|---|
| macOS 15 | Apple Silicon | Set up; **no completed run yet**, because GitHub is short of these machines. The Mac app contains Apple Silicon code that has not been run by the tests | Not yet |
| macOS 15 | Intel | Passed on the newest completed run | Not yet |
| macOS 10.13 to 14 | Intel, Apple Silicon | **Not tested.** The build targets 10.13 and newer | Not yet |
| Windows Server 2022 (same family as Windows 10 and 11) | x64 | Every build | Not yet |
| Windows 10 (1607 or newer), Windows 11 | x64 | **Not tested directly** | Not yet |

Macs from 2015 run up to macOS 12, so they depend on the untested macOS 10.13 to 14 row until someone tries one.

The app has also been built with Xcode 27.3 on one of our own iMacs, and an early version was opened there. Its model and macOS version still need adding here.

## Compilers

| Platform | Compiler |
|---|---|
| macOS | Xcode default on GitHub's `macos-15` image |
| Windows | Visual Studio 2022 |
| Linux (tests only) | GCC 13 |

## Audio interfaces

| Interface | System | Driver | Sample rate and buffer | Result |
|---|---|---|---|---|
| None recorded yet | | | | |
