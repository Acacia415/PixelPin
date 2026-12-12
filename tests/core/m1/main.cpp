#include <gtest/gtest.h>
#include <QGuiApplication>

int main(int argc, char* argv[]) {
    testing::InitGoogleTest(&argc, argv);
    if (qgetenv("QT_QPA_PLATFORM") == "windows") {
        const QGuiApplication app(argc, argv);
        return RUN_ALL_TESTS();
    }
    const QCoreApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
