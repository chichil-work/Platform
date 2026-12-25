#pragma once

#include <filesystem>
#include <functional>
#include <string>

namespace platform::server {

// Куда пишет сервер, который работает в фоне. configured - строка log файла настроек; пусто -
// platform/server.log в каталоге $XDG_STATE_HOME или ~/.local/state. std::runtime_error, если и
// домашнего каталога нет.
std::filesystem::path logPath(const std::string& configured);

// Запускает serve в отдельном процессе и ждёт, пока тот вызовет detach (D-113). До этого вывод
// serve виден в терминале, а Ctrl+C прерывает запуск. detach отделяет процесс от терминала и
// направляет его вывод в конец файла log. Возвращает 0; если serve закончилась раньше - её код.
//
// Возвращается в обоих процессах: в новом - с кодом serve. Вызывать, пока нет других потоков и
// подключений. std::runtime_error, если log не открыть: тогда новый процесс не создаётся.
int runInBackground(const std::filesystem::path& log,
                    const std::function<int(const std::function<void()>& detach)>& serve);

} // namespace platform::server
