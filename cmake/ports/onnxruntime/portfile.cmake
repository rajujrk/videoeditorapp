# Official Microsoft.ML.OnnxRuntime 1.31.0 prebuilt C/C++ package from NuGet (api.nuget.org).
# Used instead of vcpkg's source build because github.com/microsoft/onnxruntime release tarballs
# return HTTP 404, and the signed prebuilt runtime avoids compiling 25+ heavy transitive ports.
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_CRT_LINKAGE dynamic)

vcpkg_download_distfile(
    ORT_ARCHIVE
    URLS "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/1.31.0/microsoft.ml.onnxruntime.1.31.0.nupkg"
    FILENAME "microsoft.ml.onnxruntime-1.31.0.zip"
    SHA512 27b6ab4e7fbb9eb59d67e3c5d9297d68d5b5fc16b90c2b75cb0677af99772caab38f7c3ca02ec297fb9a806dd7a758afb98258400312b9ec3479fffbe1fed70b
)

set(ORT_SRC "${CURRENT_BUILDTREES_DIR}/src/ort-1.31.0")
file(REMOVE_RECURSE "${ORT_SRC}")
vcpkg_extract_archive(
    ARCHIVE "${ORT_ARCHIVE}"
    DESTINATION "${ORT_SRC}"
)

file(GLOB ORT_HEADERS
    "${ORT_SRC}/build/native/include/*.h"
    "${ORT_SRC}/build/native/include/*.inc"
)
file(INSTALL ${ORT_HEADERS} DESTINATION "${CURRENT_PACKAGES_DIR}/include/onnxruntime")

if(VCPKG_TARGET_IS_OSX)
    if(VCPKG_TARGET_ARCHITECTURE STREQUAL "arm64")
        set(ORT_RID "osx-arm64")
    else()
        message(FATAL_ERROR "Microsoft.ML.OnnxRuntime 1.31.0 only ships arm64 macOS binaries (got ${VCPKG_TARGET_ARCHITECTURE})")
    endif()
    file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/lib" "${CURRENT_PACKAGES_DIR}/debug/lib")
    file(COPY_FILE
        "${ORT_SRC}/runtimes/${ORT_RID}/native/libonnxruntime.dylib"
        "${CURRENT_PACKAGES_DIR}/lib/libonnxruntime.1.dylib"
    )
    file(CREATE_LINK "libonnxruntime.1.dylib" "${CURRENT_PACKAGES_DIR}/lib/libonnxruntime.dylib" SYMBOLIC)
    file(COPY_FILE
        "${ORT_SRC}/runtimes/${ORT_RID}/native/libonnxruntime.dylib"
        "${CURRENT_PACKAGES_DIR}/debug/lib/libonnxruntime.1.dylib"
    )
    file(CREATE_LINK "libonnxruntime.1.dylib" "${CURRENT_PACKAGES_DIR}/debug/lib/libonnxruntime.dylib" SYMBOLIC)
elseif(VCPKG_TARGET_IS_WINDOWS)
    if(VCPKG_TARGET_ARCHITECTURE STREQUAL "arm64")
        set(ORT_RID "win-arm64")
    else()
        set(ORT_RID "win-x64")
    endif()
    file(INSTALL
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime.dll"
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime_providers_shared.dll"
        DESTINATION "${CURRENT_PACKAGES_DIR}/bin"
    )
    file(INSTALL
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime.lib"
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime_providers_shared.lib"
        DESTINATION "${CURRENT_PACKAGES_DIR}/lib"
    )
    file(INSTALL
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime.dll"
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime_providers_shared.dll"
        DESTINATION "${CURRENT_PACKAGES_DIR}/debug/bin"
    )
    file(INSTALL
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime.lib"
        "${ORT_SRC}/runtimes/${ORT_RID}/native/onnxruntime_providers_shared.lib"
        DESTINATION "${CURRENT_PACKAGES_DIR}/debug/lib"
    )
elseif(VCPKG_TARGET_IS_LINUX)
    if(VCPKG_TARGET_ARCHITECTURE STREQUAL "arm64")
        set(ORT_RID "linux-arm64")
    else()
        set(ORT_RID "linux-x64")
    endif()
    file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/lib" "${CURRENT_PACKAGES_DIR}/debug/lib")
    file(COPY_FILE
        "${ORT_SRC}/runtimes/${ORT_RID}/native/libonnxruntime.so"
        "${CURRENT_PACKAGES_DIR}/lib/libonnxruntime.so.1"
    )
    file(CREATE_LINK "libonnxruntime.so.1" "${CURRENT_PACKAGES_DIR}/lib/libonnxruntime.so" SYMBOLIC)
    file(INSTALL
        "${ORT_SRC}/runtimes/${ORT_RID}/native/libonnxruntime_providers_shared.so"
        DESTINATION "${CURRENT_PACKAGES_DIR}/lib"
    )
    file(COPY_FILE
        "${ORT_SRC}/runtimes/${ORT_RID}/native/libonnxruntime.so"
        "${CURRENT_PACKAGES_DIR}/debug/lib/libonnxruntime.so.1"
    )
    file(CREATE_LINK "libonnxruntime.so.1" "${CURRENT_PACKAGES_DIR}/debug/lib/libonnxruntime.so" SYMBOLIC)
    file(INSTALL
        "${ORT_SRC}/runtimes/${ORT_RID}/native/libonnxruntime_providers_shared.so"
        DESTINATION "${CURRENT_PACKAGES_DIR}/debug/lib"
    )
else()
    message(FATAL_ERROR "Unsupported target platform for onnxruntime overlay port")
endif()

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/onnxruntimeConfig.cmake.in"
     DESTINATION "${CURRENT_PACKAGES_DIR}/share/onnxruntime"
     RENAME "onnxruntimeConfig.cmake")

vcpkg_install_copyright(FILE_LIST "${ORT_SRC}/LICENSE")
