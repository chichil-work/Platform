#include <gtest/gtest.h>

#include <QApplication>
#include <QtGlobal>
#include <string_view>

int main(int argc, char* argv[]) {
    testing::InitGoogleTest(&argc, argv);
    qputenv("QT_QPA_PLATFORM", "offscreen");
    if (!std::string_view(PLATFORM_TEST_FONTS).empty()) {
        qputenv("QT_QPA_FONTDIR", PLATFORM_TEST_FONTS);
    }
    const QApplication application(argc, argv);
    return RUN_ALL_TESTS();
}
