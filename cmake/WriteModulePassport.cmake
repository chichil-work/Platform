# Дописывает в паспорт модуля имена и хеши его библиотек. Запускается при сборке, когда они готовы:
#   cmake -DTEMPLATE=... -DOUTPUT=... -DSHARED=... [-DSERVER=...] [-DCLIENT=...] -P WriteModulePassport.cmake
file(READ "${TEMPLATE}" text)
foreach(part IN ITEMS SHARED SERVER CLIENT)
    if("${${part}}" STREQUAL "")
        continue()
    endif()
    string(TOLOWER "${part}" prefix)
    get_filename_component(name "${${part}}" NAME)
    file(SHA256 "${${part}}" hash)
    string(APPEND text "${prefix}_library = ${name}\n${prefix}_sha256 = ${hash}\n")
endforeach()
file(WRITE "${OUTPUT}" "${text}")
