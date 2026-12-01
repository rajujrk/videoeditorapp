# Cross-Platform Support (macOS, Windows, Linux)

TechieVideoEditor was originally built for macOS (Apple Silicon) and now supports building and running on **Windows 10/11 (x64)** and **Linux (x64)** as well.

## Platform Architecture Matrix

| Subsystem | macOS (Apple Silicon) | Windows (x64) | Linux (x64) |
|---|---|---|---|
| **Core timeline (`core/`)** | Plain C++20 | Plain C++20 | Plain C++20 |
| **UI (`ui/shell/`, `ui/theme/`)** | Qt 6.7+ Quick | Qt 6.7+ Quick | Qt 6.7+ Quick |
| **GPU Compositor (`engine/gpu/`, `FrameCompositor`)** | Qt RHI **Metal** (zero-copy `CVPixelBuffer`) | Qt RHI **Direct3D 11** (`PixelBuffer` upload) | Qt RHI **OpenGL / OpenGL ES** (`PixelBuffer` upload) |
| **GLSL Shader Editor (`ShaderEffects`)** | `QShaderBaker` → MSL + SPIR-V | `QShaderBaker` → HLSL 50 + SPIR-V | `QShaderBaker` → GLSL 150 + SPIR-V |
| **Video Decode (`VideoDecoder`)** | FFmpeg + VideoToolbox | FFmpeg multi-threaded software | FFmpeg multi-threaded software |
| **Video Encode (`MediaWriter`)** | VideoToolbox (`h264`/`hevc`/`prores`) + `prores_ks` | NVENC / QSV / AMF / MF → LGPL `libopenh264` + `prores_ks` | NVENC / VAAPI / QSV → LGPL `libopenh264` + `prores_ks` |
| **Audio Playback & Recording** | `miniaudio` (CoreAudio) | `miniaudio` (WASAPI) | `miniaudio` (PulseAudio / ALSA / PipeWire) |
| **On-Device Speech Captions** | `whisper.cpp` (ggml Metal) | `whisper.cpp` (ggml CPU) | `whisper.cpp` (ggml CPU) |
| **Speech Cleanup (DeepFilterNet3 + RNNoise)** | ONNX Runtime + Accelerate vDSP | ONNX Runtime + portable C++20 STFT | ONNX Runtime + portable C++20 STFT |
| **Cloud AI (BYOK)** | Claude, OpenAI, Google, ElevenLabs (macOS Keychain) | Claude, OpenAI, Google, ElevenLabs (Windows Credential Manager) | Claude, OpenAI, Google, ElevenLabs (user-only `0600` config) |
| **Audio Plug-ins** | Audio Units + VST3 | VST3 (`C:\Program Files\Common Files\VST3`) | VST3 (`~/.vst3`, `/usr/lib/vst3`) |
| **Imports** | Photos, Music, Devices, Folders | Pictures, Music, Folders | Pictures, Music, `/media`, Folders |
| **Apple-only Vision / Capture / Live Photos** | Apple Vision, Core ML depth, ScreenCaptureKit, Live Photo | Gracefully guarded (future ONNX/DXGI/PipeWire targets) | Gracefully guarded (future ONNX/PipeWire targets) |

## Building on Linux (Ubuntu / Debian)

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build pkg-config git curl zip unzip tar \
  libgl1-mesa-dev libxkbcommon-dev libasound2-dev libpulse-dev nasm yasm

# Install Qt 6.7+ (via aqtinstall, Qt installer, or distro packages)
# Point CMAKE_PREFIX_PATH to your Qt 6 installation.
export VCPKG_ROOT=~/vcpkg
cmake --preset linux-release -DCMAKE_PREFIX_PATH="/path/to/Qt/6.7/gcc_64"
cmake --build --preset linux-release
ctest --preset linux-release -R tve_core_tests
```

## Building on Windows (x64, Visual Studio 2022 + Ninja)

Run from a **x64 Native Tools Command Prompt for VS 2022** (or PowerShell with `vcvars64` loaded):

```powershell
$env:VCPKG_ROOT = "C:\vcpkg"
cmake --preset windows-release -DCMAKE_PREFIX_PATH="C:\Qt\6.7.3\msvc2022_64"
cmake --build --preset windows-release
ctest --preset windows-release -R tve_core_tests
```

## Building on macOS (Apple Silicon)

Unchanged from the original workflow:

```bash
export VCPKG_ROOT=~/vcpkg
cmake --preset macos-release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build --preset macos-release
ctest --preset macos-release
```
