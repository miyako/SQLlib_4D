---
title: Building and packaging
permalink: /building/
---

# Building and packaging

## Requirements

- CMake 3.20 or newer.
- A C99 compiler.
- OpenSSL development files when `FOURD_WITH_TLS` is ON (the default).
- Apple: Xcode command-line tools for universal builds.
- Windows: Visual Studio 2019 or newer, or a MinGW toolchain.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The default configuration builds:

- `fourd` — shared library (`libfourd.so`, `libfourd.dylib` or `fourd.dll`);
- `fourd_static` — static library;
- `fourd_test_units`, `fourd_test_protocol` — test executables;
- `fourd_example_query`, `fourd_example_params` — examples.

## Options

| Option | Default | Description |
| --- | --- | --- |
| `FOURD_BUILD_SHARED` | ON | Build the shared library. |
| `FOURD_BUILD_STATIC` | ON | Build the static library. |
| `FOURD_BUILD_TESTS` | ON (top-level) | Build the unit tests. |
| `FOURD_BUILD_EXAMPLES` | ON (top-level) | Build the examples. |
| `FOURD_ENABLE_LIVE_TESTS` | OFF | Register tests that need a live 4D server. |
| `FOURD_LIVE_TEST_TLS` | empty | `required`, `preferred` or `disabled` TLS mode for the live test. |
| `FOURD_WITH_TLS` | ON | Compile TLS support and link OpenSSL. |

At least one of `FOURD_BUILD_SHARED` and `FOURD_BUILD_STATIC` must be enabled.

## OpenSSL

CMake looks for OpenSSL with `find_package(OpenSSL)`. For a custom prefix:

```sh
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/openssl@4
```

To omit TLS support entirely:

```sh
cmake -S . -B build -DFOURD_WITH_TLS=OFF
```

When TLS is disabled, no OpenSSL headers or libraries are required and the
TLS options become no-ops. `fourd_is_tls_active()` remains available and returns
zero.

## Install

```sh
cmake --install build --prefix /usr/local
```

The install includes the public header, shared and static libraries, a
CMake package and a pkg-config file. Consumers can use either:

```cmake
find_package(fourd CONFIG REQUIRED)
target_link_libraries(app PRIVATE fourd::fourd)
```

or:

```sh
pkg-config --cflags --libs fourd
```

## Windows notes

- Use `-A x64` (or your chosen platform) with the Visual Studio generator.
- Shared and static libraries have distinct output names on Windows:
  `fourd.dll` plus `fourd.lib` for the import library, and
  `fourd_static.lib` for the static archive.
- When OpenSSL is linked dynamically, `fourd.dll` depends on the OpenSSL
  runtime DLLs used at build time. Include those DLLs when distributing a
  binary package. The release workflow uses vcpkg's default static OpenSSL
  triplet and copies any runtime DLLs that are present.

The recommended setup uses vcpkg, which supplies the OpenSSL headers, import
libraries and toolchain file in one step:

```powershell
vcpkg install openssl:x64-windows
cmake -S . -B build -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_INSTALLATION_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Release
```

## macOS universal builds

```sh
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
  -DOPENSSL_USE_STATIC_LIBS=ON \
  -DOPENSSL_ROOT_DIR=/path/to/universal-openssl
cmake --build build --parallel
```

OpenSSL must itself be built for both architectures when `FOURD_WITH_TLS=ON`.
The release workflow builds a universal OpenSSL static library before
configuring this project.

## Cross-compilation and package naming

The release workflow uses three native matrix entries:

- macOS universal;
- Windows x64;
- Linux x64 and Linux arm64.

Each release archive uses a stable name (`fourd-<version>-<platform>…`) and
contains the installed `include/`, `lib/`, `bin/` (Windows), README, CHANGELOG
and licences.
