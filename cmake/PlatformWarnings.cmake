# Строгие предупреждения компилятора. Применять только к целям проекта,
# не к сторонним библиотекам.

option(PLATFORM_WARNINGS_AS_ERRORS "Считать предупреждения компилятора ошибками" OFF)

function(platform_set_warnings target)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wconversion
            -Wsign-conversion
            -Wnon-virtual-dtor
            -Wold-style-cast
            -Woverloaded-virtual
            -Wcast-align
            -Wnull-dereference
        )
        if(PLATFORM_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    elseif(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
        if(PLATFORM_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    endif()
endfunction()

# Файлы, которые подключают Boost.Asio. GCC 13 после встраивания кода Asio видит в его сравнении
# исполнителей мнимый нулевой указатель и выдаёт -Wnull-dereference уже по нашему файлу: пометка
# заголовков как системных тут не помогает. Вызывать в том же каталоге, где создана цель.
function(platform_asio_sources)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS -Wno-null-dereference)
    endif()
endfunction()
