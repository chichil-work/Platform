#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace platform::client {

// Соединение с сервером (D-070). Каждый вызов ждёт ответа, вызывать из одного потока.
// Бросает ConnectionError, ServerError, а на непонятный ответ - protocol::ProtocolError.
// Уведомления читаются, пока идёт любой вызов, и копятся до waitForChanges.
class ServerConnection {
public:
    // Подключается и проверяет сертификат. timeout - срок каждого запроса и подключения.
    explicit ServerConnection(const ServerAddress& address,
                              std::chrono::milliseconds timeout = std::chrono::seconds(30));
    ServerConnection(const ServerConnection&) = delete;
    ServerConnection& operator=(const ServerConnection&) = delete;
    ~ServerConnection();

    // Можно до openInfobase.
    ServerInfo serverInfo();
    // Байты файла из ServerInfo::files, начиная с offset; сколько их, решает сервер. Можно до
    // входа. ServerError с кодом BadRequest - такого файла в поставке сервера нет.
    std::string readFilePart(const DeliveryFile& file, std::uint64_t offset);
    // Сверяет версии, выбирает информационную базу и собирает её схему, один раз на соединение.
    // Клиент другой версии или не из поставки сервера не работает: ServerError с кодом
    // VersionMismatch (D-071, D-139). Нет модуля
    // базы или его описание другое - ServerError с кодом SchemaMismatch (D-064), соединение больше
    // не нужно.
    OpenedInfobase openInfobase(const std::string& name, const SchemaOf& schemaOf);
    // Вход после openInfobase (D-065), один раз на соединение. Неверный логин или пароль -
    // ServerError с кодом AuthFailed; после него сервер отвечает с растущей задержкой. До входа у
    // соединения 10 секунд с подключения, поэтому пароль нужно спросить до него.
    User login(const std::string& login, const std::string& password);
    // Записи по id после входа, результаты в порядке items. Не больше protocol::kMaxFetchItems
    // записей; если ответ не помещается в сообщение - ServerError с кодом ResponseTooLarge.
    std::vector<protocol::FetchResult> fetch(const std::vector<protocol::FetchItem>& items);
    // Сохраняет пакет от имени вошедшего пользователя: все записи или ни одной. Результаты в
    // порядке пакета, их принимает Record::acceptChanges. id пакета создаёт вызывающий. Если
    // после отправки пришёл ConnectionError, тот же пакет с тем же id повторяют в новом
    // соединении: сервер узнаёт его и отвечает прежним результатом. Не больше
    // protocol::kMaxCommitChanges записей.
    //   CommitConflict, CommitInvalid; ServerError с кодом MissingReference - ссылка на запись,
    //   которой нет.
    // postponed - отложенное (D-091), которое удаляется вместе с сохранением.
    std::vector<protocol::SavedRecord> commit(const kernel::Commit& commit,
                                              const std::vector<kernel::Uuid>& postponed = {});
    // Подписывается на изменения records (D-085), заменяя прежний набор; пустой список -
    // отписаться от всего. Только после входа. Неизвестный Record - ServerError с кодом
    // BadRequest, набор прежний. Чтобы не пропустить изменение, сначала subscribe, потом fetch.
    void subscribe(const std::vector<std::string>& records);
    // Записи, которые после прошлого вызова сохранили другие. Если таких нет, ждёт первого
    // уведомления не дольше timeout; пустой список - срок вышел, соединение остаётся рабочим.
    // Версия не новее известной - не новость. Срок простоя на сервере ожидание не продлевает:
    // это делает ping, и это забота вызывающего.
    std::vector<protocol::ChangedRecord> waitForChanges(std::chrono::milliseconds timeout);
    // Закрывает и открывает формы пользователя (D-095), удаляет ненужное отложенное и отдаёт всё
    // открытое и отложенное. Без изменений - просто списки. Что их изменило другое соединение, это
    // соединение не сообщает.
    protocol::WorkspaceState changeForms(const protocol::FormChanges& changes);
    // Откладывает правки (D-091) под номером id, его создаёт вызывающий: повтор с ним безвреден. У
    // записи бывает одно отложенное: другое заменяется, только если его номер - replaces.
    // ServerError с кодом AccessDenied - нет права читать Record, LimitReached - отложено уже
    // protocol::kMaxPostponed записей.
    protocol::PostponeResult postpone(const kernel::Uuid& id, const protocol::Draft& draft,
                                      const std::optional<kernel::Uuid>& replaces = {});
    // nullopt - такого отложенного нет. Чужое от него не отличить.
    std::optional<protocol::Draft> fetchPostponed(const kernel::Uuid& id);
    // Часть списка записей (D-097, D-102). Без права читать Record - пустая, как у пустой таблицы.
    // ServerError с кодом BadRequest - запрос не подходит к описанию Record.
    kernel::ListPage list(const kernel::ListQuery& query);
    // Какие Record пользователь вправе читать (D-133), на сейчас.
    protocol::Catalog fetchCatalog();
    // Представления записей (D-135) в порядке records, не больше protocol::kMaxPresentations.
    // Пусто - у Record его нет или нет записи.
    std::vector<kernel::Value> fetchPresentations(const std::vector<protocol::RecordRef>& records);
    // История записи (D-136). Без права читать Record - пустая, как у записи, которой нет.
    protocol::History fetchHistory(const protocol::HistoryQuery& query);
    // Запись в прежней версии. nullopt - нет записи, такой версии или права читать.
    std::optional<kernel::RecordSnapshot>
    fetchVersion(const std::string& record, const kernel::Uuid& id, std::int64_t version);
    // Сервер закрывает соединение после 60 минут без сообщений, ping его продлевает.
    void ping();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform::client
