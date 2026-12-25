#pragma once

#include <platform/kernel/Uuid.hpp>

#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>

namespace platform::server::test {

// Самоподписанный сертификат для 127.0.0.1 и его ключ во временном каталоге. Он же - файл
// доверенных сертификатов клиента. Деструктор удаляет каталог.
class TestCertificate {
public:
    // validFor - сколько секунд он ещё действует; меньше нуля - срок уже вышел.
    explicit TestCertificate(long validFor = 24 * 3600) {
        std::filesystem::create_directories(directory_);
        const Owned<EVP_PKEY> key(EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256"),
                                  &EVP_PKEY_free);
        const Owned<X509> certificate(X509_new(), &X509_free);
        require(key && certificate);

        X509* x509 = certificate.get();
        require(X509_set_version(x509, 2) == 1);
        require(ASN1_INTEGER_set(X509_get_serialNumber(x509), 1) == 1);
        require(X509_gmtime_adj(X509_getm_notBefore(x509), -3600) != nullptr);
        require(X509_gmtime_adj(X509_getm_notAfter(x509), validFor) != nullptr);
        require(X509_set_pubkey(x509, key.get()) == 1);
        X509_NAME* name = X509_get_subject_name(x509);
        const std::string title = "platform test";
        require(X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_UTF8,
                                           reinterpret_cast<const unsigned char*>(title.c_str()),
                                           -1, -1, 0) == 1);
        require(X509_set_issuer_name(x509, name) == 1);
        addExtension(x509, NID_basic_constraints, "critical,CA:TRUE");
        addExtension(x509, NID_subject_alt_name, "IP:127.0.0.1");
        require(X509_sign(x509, key.get(), EVP_sha256()) != 0);

        const Owned<BIO, int> certificateOut(BIO_new_file(certificateFile().c_str(), "w"),
                                             &BIO_free);
        require(certificateOut && PEM_write_bio_X509(certificateOut.get(), x509) == 1);
        const Owned<BIO, int> keyOut(BIO_new_file(keyFile().c_str(), "w"), &BIO_free);
        require(keyOut && PEM_write_bio_PrivateKey(keyOut.get(), key.get(), nullptr, nullptr, 0,
                                                   nullptr, nullptr) == 1);
    }
    TestCertificate(const TestCertificate&) = delete;
    TestCertificate& operator=(const TestCertificate&) = delete;
    ~TestCertificate() {
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }

    std::string certificateFile() const { return (directory_ / "server.crt").string(); }
    std::string keyFile() const { return (directory_ / "server.key").string(); }

private:
    template <typename T, typename Result = void> using Owned = std::unique_ptr<T, Result (*)(T*)>;

    static void require(bool done) {
        if (!done) {
            throw std::runtime_error("Не удалось создать сертификат для теста");
        }
    }

    static void addExtension(X509* x509, int nid, const char* value) {
        X509V3_CTX context{};
        X509V3_set_ctx(&context, x509, x509, nullptr, nullptr, 0);
        const Owned<X509_EXTENSION> extension(X509V3_EXT_conf_nid(nullptr, &context, nid, value),
                                              &X509_EXTENSION_free);
        require(extension && X509_add_ext(x509, extension.get(), -1) == 1);
    }

    const std::filesystem::path directory_ =
        std::filesystem::temp_directory_path() /
        ("platform_test_" + kernel::Uuid::generateV7().toString());
};

} // namespace platform::server::test
