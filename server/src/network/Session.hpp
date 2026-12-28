#pragma once

#include "ConnectionPool.hpp"
#include "Delivery.hpp"
#include "InfobaseRegistry.hpp"
#include "Login.hpp"
#include "NetworkServer.hpp"
#include "Replies.hpp"
#include "ServedInfobase.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/storage/AccessRights.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>

#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

namespace platform::server {

class Session;

// Общее для всех соединений сервера. Всё, кроме log, workers, registry и delivery, - только из
// потока сети.
struct SessionContext {
    InfobaseRegistry& registry;
    NetworkServer::Log log;
    NetworkTimeouts timeouts;
    // nullptr - клиентов сервер не раздаёт.
    std::shared_ptr<const Delivery> delivery = nullptr;
    // Базы, у которых сейчас есть сессии.
    ServedInfobases served = {};
    // Общие потоки: открытие закрытой базы и проверка пароля (D-083). Создаёт start.
    std::unique_ptr<boost::asio::thread_pool> workers = {};
    // Закрывает соединения потерянных баз.
    std::function<void()> closeLost = {};
    bool stopping = false;
    // Открытые соединения.
    std::set<std::shared_ptr<Session>> sessions = {};
};

// Одно соединение, только в потоке сети. Пока работает run, оно в SessionContext::sessions.
class Session : public std::enable_shared_from_this<Session> {
public:
    // tls и server должны жить дольше.
    Session(boost::asio::ip::tcp::socket socket, boost::asio::ssl::context& tls,
            SessionContext& server);

    boost::asio::awaitable<void> run();
    // Без начатого запроса соединение закрывается сразу, иначе - после ответа. Задержка входа
    // прерывается.
    void stop() noexcept;
    // То же, если база потеряна (D-082).
    void closeIfLost() noexcept;

    // Вошёл в эту базу и подписан хотя бы на один Record из changes.
    bool awaits(const ServedInfobase& infobase,
                const std::vector<protocol::ChangedRecord>& changes) const noexcept;
    // Вошёл в эту базу под этим пользователем.
    bool belongsTo(const ServedInfobase& infobase, const kernel::Uuid& user) const noexcept;
    // Только после входа, см. awaits и belongsTo.
    const kernel::Uuid& userId() const { return user_->id; }
    // Ставит в очередь уведомления о тех changes, на чьи Record подписан и какие вправе читать.
    // Очередь переполнена - закрывает соединение.
    void notify(const std::vector<protocol::ChangedRecord>& changes,
                const storage::AccessRights& rights);
    // Ставит в очередь сообщение, что открытые формы или отложенное изменило другое соединение
    // (D-095).
    void notifyWorkspaceChanged();

private:
    // Сервер останавливается или база потеряна: после ответа соединение закроет run.
    bool ending() const noexcept;
    void closeAfterReply() noexcept;
    // Читает запросы и отвечает на них, пока соединение не пора закрыть.
    boost::asio::awaitable<void> serve();
    // Отдаёт ответ писателю и ждёт, пока он уйдёт. Бросает ошибку записи.
    boost::asio::awaitable<void> send(const protocol::v1::Envelope& reply);
    // Писатель - единственный, кто пишет в канал (D-085): сначала ответ, потом уведомления.
    // Работает, пока есть что писать.
    void startWriter();
    boost::asio::awaitable<void> writeQueued();
    // Ждёт, пока писатель отправит ответ или закончит.
    boost::asio::awaitable<void> waitForWriter();

    boost::asio::awaitable<protocol::v1::Envelope> answer(const protocol::v1::Envelope& request);
    boost::asio::awaitable<void> readFilePart(const protocol::v1::FilePartRequest& request,
                                              protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> handshake(const protocol::v1::Handshake& request,
                                           protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> login(const protocol::v1::Auth& request,
                                       protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetch(const protocol::v1::Fetch& request,
                                       protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> commit(const protocol::v1::Commit& request,
                                        protocol::v1::Envelope& reply);
    void subscribe(const protocol::v1::Subscribe& request, protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> changeForms(const protocol::v1::ChangeForms& request,
                                             protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> postpone(const protocol::v1::Postpone& request,
                                          protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetchPostponed(const protocol::v1::FetchPostponed& request,
                                                protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> list(const protocol::v1::List& request,
                                      protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetchCatalog(protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetchPresentations(const protocol::v1::FetchPresentations& request,
                                                    protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetchHistory(const protocol::v1::FetchHistory& request,
                                              protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetchVersion(const protocol::v1::FetchVersion& request,
                                              protocol::v1::Envelope& reply);
    // Выполняет action(ConnectionPool&) в потоках базы. nullopt - не удалось: отказ уже в reply, а
    // неожиданная ошибка - в журнале после слов failed. InvalidRequest из action - тоже отказ.
    // action захватывает только то, что живёт дольше потоков, остальное - по значению.
    template <typename Action>
    boost::asio::awaitable<std::optional<std::invoke_result_t<const Action&, ConnectionPool&>>>
    perform(Action action, const char* failed, protocol::v1::Envelope& reply);
    bool lost() const noexcept;
    // Ответ на запрос к потерянной базе. Заодно закрывает остальные её соединения.
    void replyLost(protocol::v1::Envelope& reply);

    SessionContext& server_;
    protocol::MessageChannel channel_;
    boost::asio::steady_timer delay_;
    // До входа срок общий на всё: отказы и Ping его не продлевают. После каждой части файла он
    // начинается заново: клиент качается дольше.
    std::chrono::steady_clock::time_point greetingDeadline_;
    // Выбирается в Handshake.
    std::shared_ptr<ServedInfobase> infobase_;
    // После входа.
    std::optional<LoginUser> user_;
    // Запрос принят, ответ ещё не отправлен.
    bool busy_ = false;
    // Record, об изменении которых сообщать.
    std::set<std::string> subscriptions_;
    ChangeQueue changes_;
    // Сказать клиенту, что открытые формы или отложенное изменились. Сколько раз - неважно.
    bool workspaceChanged_ = false;
    // Ответ, который писатель ещё не отправил.
    const protocol::v1::Envelope* reply_ = nullptr;
    bool writing_ = false;
    std::exception_ptr writeFailure_;
    // Срок не наступает: cancel будит того, кто ждёт писателя.
    boost::asio::steady_timer written_;
    // Соединение заканчивается, уведомления больше не нужны.
    bool closing_ = false;
};

} // namespace platform::server
