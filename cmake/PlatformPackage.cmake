# Пакет платформы для прикладных разработчиков (D-126): сервер, клиент, открытые заголовки kernel и
# storage, их библиотеки и функции CMake для модулей. Исходников платформы и модулей в нём нет.
# Создаёт пакет команда cpack в каталоге сборки, лежит он в package/.
include(CMakePackageConfigHelpers)

set(PLATFORM_PACKAGE_LABEL "" CACHE STRING
    "Что написать в имени пакета вместо версии, например dev")
set(PLATFORM_PACKAGE_COMMIT "" CACHE STRING "Из какого коммита собран пакет")

set(cmakeDir lib/cmake/Platform)
set(programs platform_client platform_loader)
set(libraries platform_kernel)
set(headers kernel)
if(PLATFORM_BUILD_SERVER)
    list(APPEND programs platform_server)
    list(APPEND libraries platform_storage)
    list(APPEND headers storage)
endif()

# Пакет распаковывают куда угодно, поэтому библиотеки ищутся рядом с тем, кому они нужны.
set_target_properties(${programs} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
set_target_properties(${libraries} PROPERTIES INSTALL_RPATH "$ORIGIN")
foreach(library IN LISTS libraries)
    string(REPLACE "platform_" "" name "${library}")
    set_target_properties(${library} PROPERTIES EXPORT_NAME "${name}")
endforeach()
install(TARGETS ${programs} RUNTIME DESTINATION bin)
install(TARGETS ${libraries} EXPORT PlatformTargets
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    INCLUDES DESTINATION include
)
foreach(name IN LISTS headers)
    # В generated - Export.hpp и BuildKey.hpp.
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/${name}/include/" "${CMAKE_BINARY_DIR}/${name}/generated/"
        DESTINATION include
        FILES_MATCHING PATTERN "*.hpp"
    )
endforeach()
# Сюда добавляют модули. Своих в пакете нет: они выпускаются отдельно.
install(DIRECTORY DESTINATION lib/modules)

install(EXPORT PlatformTargets NAMESPACE platform:: DESTINATION ${cmakeDir})
get_property(PLATFORM_KERNEL_KEY GLOBAL PROPERTY PLATFORM_BUILD_KEY_kernel)
get_property(PLATFORM_STORAGE_KEY GLOBAL PROPERTY PLATFORM_BUILD_KEY_storage)
configure_package_config_file(
    "${CMAKE_SOURCE_DIR}/package/PlatformConfig.cmake.in"
    "${CMAKE_BINARY_DIR}/package-files/PlatformConfig.cmake"
    INSTALL_DESTINATION ${cmakeDir}
)
write_basic_package_version_file(
    "${CMAKE_BINARY_DIR}/package-files/PlatformConfigVersion.cmake"
    COMPATIBILITY AnyNewerVersion
)
set(PLATFORM_COMMIT_LINE "")
if(PLATFORM_PACKAGE_COMMIT)
    set(PLATFORM_COMMIT_LINE "commit = ${PLATFORM_PACKAGE_COMMIT}\n")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/package-files/platform.txt" CONTENT
"version = @PROJECT_VERSION@
key = @PLATFORM_KERNEL_KEY@
@PLATFORM_COMMIT_LINE@" @ONLY)
install(FILES
    "${CMAKE_BINARY_DIR}/package-files/PlatformConfig.cmake"
    "${CMAKE_BINARY_DIR}/package-files/PlatformConfigVersion.cmake"
    cmake/BuildDelivery.cmake
    cmake/PackModules.cmake
    cmake/PlatformBuildKey.cmake
    cmake/PlatformCompiler.cmake
    cmake/PlatformLibraries.cmake
    cmake/PlatformModules.cmake
    cmake/PlatformRecords.cmake
    cmake/PlatformSanitizers.cmake
    cmake/PlatformWarnings.cmake
    cmake/WriteModulePassport.cmake
    package/DeliveryReadme.md
    DESTINATION ${cmakeDir}
)
install(FILES "${CMAKE_BINARY_DIR}/package-files/platform.txt" package/README.md DESTINATION .)
install(DIRECTORY package/example DESTINATION .)

if(WIN32)
    # Эти библиотеки скомпонованы внутрь программ, их лицензии требуют приложить свой текст.
    foreach(library IN ITEMS abseil openssl protobuf utf8-range)
        install(FILES "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${library}/copyright"
            DESTINATION licenses
            RENAME "${library}.txt"
        )
    endforeach()
    # Библиотеки Visual C++ - рядом с программами: на чужом компьютере их может не быть (D-140).
    # Отладочные распространять нельзя.
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
        include(InstallRequiredSystemLibraries)
        if(NOT CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
            message(FATAL_ERROR "Не найдены библиотеки Visual C++ для пакета")
        endif()
    endif()
    set(system windows)
    string(TOLOWER "${CMAKE_BUILD_TYPE}" suffix)
    set(CPACK_GENERATOR ZIP)
else()
    # Для каждой версии ОС свой пакет: в них разные компиляторы и libpqxx (D-104).
    cmake_host_system_information(RESULT os QUERY DISTRIB_ID DISTRIB_VERSION_ID)
    list(JOIN os "-" system)
    set(suffix "")
    if(PLATFORM_ENABLE_SANITIZERS)
        set(suffix asan)
    elseif(PLATFORM_ENABLE_THREAD_SANITIZER)
        set(suffix tsan)
    elseif(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        string(TOLOWER "${CMAKE_BUILD_TYPE}" suffix)
    endif()
    set(CPACK_GENERATOR TGZ)
    set(CPACK_STRIP_FILES ON)
endif()

set(label "${PLATFORM_PACKAGE_LABEL}")
if(NOT label)
    set(label "${PROJECT_VERSION}")
endif()
set(nameParts platform "${label}" "${system}" ${suffix})
list(JOIN nameParts "-" packageName)
set(CPACK_PACKAGE_FILE_NAME "${packageName}")
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/package")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_VERBATIM_VARIABLES ON)
include(CPack)

if(PLATFORM_BUILD_TESTS)
    # Создаёт пакет, собирает с ним пример модуля и проверяет, что платформа из пакета его берёт.
    # CI публикует тот же архив, который проверен здесь.
    add_test(NAME Package.BuildsModule
        COMMAND "${CMAKE_COMMAND}"
            "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
            "-DPACKAGE_NAME=${packageName}"
            "-DCPACK=${CMAKE_CPACK_COMMAND}"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DCOMPILER=${CMAKE_CXX_COMPILER}"
            "-DBUILD_TYPE=${CMAKE_BUILD_TYPE}"
            -P "${CMAKE_SOURCE_DIR}/package/CheckPackage.cmake"
    )
    set_tests_properties(Package.BuildsModule PROPERTIES TIMEOUT 300 PROCESSORS 2)
endif()
