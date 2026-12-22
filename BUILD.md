# Build

Needs only [Zig 0.13.0](https://ziglang.org/download/) for Windows x64. From this folder:

```powershell
$env:ZIG = 'C:\path\to\zig.exe'
powershell -ExecutionPolicy Bypass -File build.ps1
```

The script builds `build\VI_Speedometer.asi`, then runs the tests against a simulated game. It copies nothing into VODKA. The first build is slow, because Zig fills its cache.

The tests also draw control images in `build\*.png`. The last line about VISE 0.9.1 (`NON VERIFIE`) is normal: that extra check needs a VISE tool that is not included here.

Code comments and script messages are in French.
