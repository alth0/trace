# MT-07 tools

Standalone host applications, test equipment and development tools are organized here. The four motorcycle firmware applications and shared ESP-IDF components remain in the repository's firmware/component directories.

| Directory | Purpose | Build or launch |
| --- | --- | --- |
| [android_mt07_telmod](android_mt07_telmod/) | Android BLE telemetry, recording and replay | `gradlew.bat assembleDebug` from the project directory |
| [windows_mt07_telmod](windows_mt07_telmod/) | Windows BLE telemetry companion | `build.ps1 -SelfTest` from the project directory, then `dist/Mt07Telemetry.exe` |
| [hil_mt07_telmod](hil_mt07_telmod/) | ESP32-S3 CAN HiL generator, serial/BLE companion and automated validation | `idf.py build` from the project directory; build the Windows application with `dotnet publish companion/Mt07Hil.csproj -c Release -r win-x64 --self-contained true -o dist/companion` |
| [sim_tools](sim_tools/) | Standalone EKF simulator, live cockpit, raw and graphical replay, Windows BLE simulator | See the [desktop build guide](sim_tools/README.md) |
| [shared_ui](shared_ui/) | Shared Windows/HiL tachometer control | Compiled into the companion apps |
| [diagnostics](diagnostics/) | GVRET CAN diagnostics and BMI270 serial plotter | `python diagnostics/check_can.py --help` or `python diagnostics/plot_bmi270.py --help` |
| [maintenance](maintenance/) | GitHub Wiki exporter and Doxygen math filter | See [documentation maintenance](../wiki/Documentation.md) |

The VS Code workspace includes this folder and a nested HiL project entry for ESP-IDF build/flash selection. The native desktop tools compile against the production EKF sources and components at the repository root. Generated builds and `dist` distributions stay in their respective projects.

[Repository overview](../README.md) · [Binary capture specification](../wiki/MT07-Binary-Format.md)
