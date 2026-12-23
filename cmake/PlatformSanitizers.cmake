# AddressSanitizer и UndefinedBehaviorSanitizer или ThreadSanitizer для целей проекта.

option(PLATFORM_ENABLE_SANITIZERS "Собирать с ASan и UBSan (GCC и Clang)" OFF)
option(PLATFORM_ENABLE_THREAD_SANITIZER "Собирать с ThreadSanitizer (GCC и Clang)" OFF)

if(PLATFORM_ENABLE_SANITIZERS AND PLATFORM_ENABLE_THREAD_SANITIZER)
    message(FATAL_ERROR
        "PLATFORM_ENABLE_SANITIZERS и PLATFORM_ENABLE_THREAD_SANITIZER вместе не работают.")
endif()

if((PLATFORM_ENABLE_SANITIZERS OR PLATFORM_ENABLE_THREAD_SANITIZER)
        AND NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(WARNING
        "Санитайзеры не действуют: компилятор ${CMAKE_CXX_COMPILER_ID} не поддерживается.")
endif()

function(platform_enable_sanitizers target)
    if(PLATFORM_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        set(flags
            -fsanitize=address,undefined
            -fno-omit-frame-pointer
            -fno-sanitize-recover=all
        )
        target_compile_options(${target} PRIVATE ${flags})
        target_link_options(${target} PRIVATE ${flags})
    endif()
    if(PLATFORM_ENABLE_THREAD_SANITIZER AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        set(flags -fsanitize=thread -fno-omit-frame-pointer)
        target_compile_options(${target} PRIVATE ${flags})
        target_link_options(${target} PRIVATE ${flags})
        # GCC предупреждает о барьерах памяти в Asio, которых TSan не видит: это не про наш код.
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            target_compile_options(${target} PRIVATE -Wno-tsan)
        endif()
    endif()
endfunction()
