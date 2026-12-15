# AddressSanitizer и UndefinedBehaviorSanitizer для целей проекта.

option(PLATFORM_ENABLE_SANITIZERS "Собирать с ASan и UBSan (GCC и Clang)" OFF)

if(PLATFORM_ENABLE_SANITIZERS AND NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(WARNING
        "PLATFORM_ENABLE_SANITIZERS не действует: "
        "компилятор ${CMAKE_CXX_COMPILER_ID} не поддерживается.")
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
endfunction()
