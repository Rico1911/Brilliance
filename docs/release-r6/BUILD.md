# Fork r6 – build and installation (Windows, gfx1201)

## Prerequisites
| Tool | Version |
|---|---|
| Windows 11 x64 | – |
| Visual Studio 2022 Build Tools | MSVC x64 (`vcvars64.bat`) |
| CMake + Ninja | CMake ≥ 3.25 |
| AMD ROCm SDK for Windows | 10.2.0 (HIP 7.17) |
| ccache (optional) | 4.x; it does not change the output |
| GPUs | 2× AMD Radeon AI PRO R9700 (`gfx1201`), current Adrenalin/PRO driver |

## Configure, build and install
```bat
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set HIP_PATH=<rocm-sdk>
set HIP_PLATFORM=amd
set HIP_DEVICE_LIB_PATH=<rocm-sdk>\lib\llvm\amdgcn\bitcode
set PATH=<rocm-sdk>\bin;<rocm-sdk>\lib\llvm\bin;%PATH%
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=win\cmake\windows-rocm.cmake ^
  -DCMAKE_BUILD_TYPE=Release -DRAD_WITH_HIP=ON -DRAD_GPU_TARGETS=gfx1201 ^
  -DRAD_BUILD_TESTS=OFF -DRAD_WITH_FFMPEG=OFF -DCMAKE_INSTALL_PREFIX=install ^
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_HIP_COMPILER_LAUNCHER=ccache
cmake --build build --parallel 32
cmake --install build --prefix install
```
- With ccache, a rebuild after a change to `abi/` headers recompiles every plugin, about 20 minutes on 32 threads.
- For the unit tests, configure a second build directory with `-DRAD_BUILD_TESTS=ON`. Then build, for example, `abi_layout_test plugin_test config_test mem_test sched_test server_test documents_test`.

## The PDF worker (optional, only for `--documents`)
`tools/build-rad-pdf.cmd` builds `rad-pdf.exe` against a pinned PDFium checkout (chromium/8209, static, no V8/XFA). Install it next to `radiance.exe` and grant the restricted SID read/execute:
```bat
icacls install\bin\rad-pdf.exe /grant *S-1-5-12:(RX)
```
The licences are in `win/licenses/pdfium/`.

## Model
The release profile expects `qwen4-35b-a3b-iq8r-df2.rad` (Qwen4-35B-A3B, IQ8R with DFlash2 drafter, 58,201,735,168 bytes, SHA256 `0d1e5635e201971665c6e304e85fe039d8a2bbbe8d857a19f70318e9b0428494`). The vision tower is `mmproj-BF16.gguf`, served by an external vision sidecar on a separate NVIDIA GPU. Models are not part of this repository.

## Verify
- Start with the profile in [OPERATIONS.md](OPERATIONS.md).
- The startup report names the plugin layout (`ABI 48`, fork `brilliance-claude` rev 1).
- Numerical identity was checked with a labelled greedy (T0) diagnostic: four fixed prompts (short, code, prose and a 26k-token archive), XHigh, 384 tokens each. The r6 build reproduces the hashes of the previous fork release r5 and of the research reference build bit for bit.
