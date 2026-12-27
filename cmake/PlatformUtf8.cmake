# Кодировка программ под Windows (D-110). Манифест объявляет UTF-8 кодировкой процесса: в ней
# приходят аргументы, пути и тексты ошибок ОС. Нужен каждой программе, и тестам тоже. На Linux
# ничего не делает.
function(platform_use_utf8 target)
    if(WIN32)
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Utf8.manifest")
    endif()
endfunction()
