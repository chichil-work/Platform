#include <platform/passport/Passport.hpp>

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::passport::parsePassport;
using platform::passport::Passport;
using platform::passport::PassportError;
using platform::passport::Version;

namespace {

const std::string kText = "# Паспорт\n"
                          "format = 1\n"
                          "name = acme\n"
                          "version = 2.3.0\n"
                          "requires = platform >=1.4 <2, trade >=2, stock\n"
                          "headers = 0123\n"
                          "built_with = trade:4567\n"
                          "provides = platform.print/1\n"
                          "shared_key = kernel:89ab compiler:gnu-13\n"
                          "shared_library = libacme.so\n"
                          "shared_sha256 = cdef\n";

std::string replaced(const std::string& from, const std::string& to) {
    std::string text = kText;
    return text.replace(text.find(from), from.size(), to);
}

std::string errorOf(const std::string& text) {
    std::istringstream stream(text);
    try {
        parsePassport(stream, "module.conf");
    } catch (const PassportError& error) {
        return error.what();
    }
    return "ошибки нет";
}

} // namespace

TEST(Passport, ReadsTextAndExplainsErrors) {
    std::istringstream text(kText);
    const Passport passport = parsePassport(text, "module.conf");
    EXPECT_EQ(passport.name, "acme");
    EXPECT_EQ(passport.version.toString(), "2.3.0");
    ASSERT_EQ(passport.requirements.size(), 3U);
    EXPECT_EQ(passport.requirements[0].toString(), "platform >=1.4.0 <2.0.0");
    for (const auto& [version, accepted] : std::vector<std::pair<std::string, bool>>{
             {"1.3.9", false}, {"1.4", true}, {"1.10.0", true}, {"2.0.0", false}}) {
        EXPECT_EQ(passport.requirements[0].accepts(Version::parse(version).value()), accepted)
            << version;
    }
    EXPECT_TRUE(passport.requirements[2].accepts({}));
    ASSERT_EQ(passport.builtWith.size(), 1U);
    EXPECT_EQ(passport.builtWith[0].name, "trade");
    EXPECT_EQ(passport.builtWith[0].hash, "4567");
    EXPECT_EQ(passport.provides, std::vector<std::string>{"platform.print/1"});
    EXPECT_EQ(passport.shared.file, "libacme.so");
    EXPECT_EQ(passport.shared.buildKey, "kernel:89ab compiler:gnu-13");
    EXPECT_FALSE(passport.server);
    EXPECT_FALSE(passport.client);

    std::istringstream withForms(kText + "client_key = ui:12 kernel:89ab\n"
                                         "client_library = libacme_client.so\n"
                                         "client_sha256 = ef01\n");
    const Passport forms = parsePassport(withForms, "module.conf");
    ASSERT_TRUE(forms.client);
    EXPECT_EQ(forms.client->file, "libacme_client.so");
    EXPECT_EQ(forms.client->buildKey, "ui:12 kernel:89ab");

    const std::vector<std::pair<std::string, std::string>> wrong = {
        {replaced("format = 1", "format = 2\nnew = 1"), "формат паспорта 2"},
        {replaced("version = 2.3.0", "version = 2.x"), "неверная версия 2.x"},
        {replaced("version = 2.3.0", "version = 1.2.3.4"), "неверная версия"},
        {replaced("trade >=2", "trade >2"), "module.conf:5: непонятно «trade >2»"},
        {replaced("trade >=2", "trade >=2 >=3"), "непонятно"},
        {replaced("headers = 0123\n", ""), "нет ключа headers"},
        {replaced("libacme.so", "../libacme.so"), "имя файла без каталога"},
        {kText + "server_library = libacme_server.so\n", "нет ключа server_sha256"},
        {kText + "extra = 1\n", "неизвестный ключ \"extra\""},
        {kText + "name = acme\n", "module.conf:12: ключ name уже задан"},
        {"\x7f"
         "ELF",
         "ключ = значение"},
    };
    for (const auto& [content, message] : wrong) {
        EXPECT_NE(errorOf(content).find(message), std::string::npos) << errorOf(content);
    }
}
