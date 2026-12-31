#include "DashboardController.hpp"
#include "mdaq/ConfigLoader.hpp"
#include "mdaq_version.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>
#include <cstdlib>
#include <filesystem>

namespace {

std::string locateConfigPath() {
    namespace fs = std::filesystem;
    if (const char* envConfig = std::getenv("MDAQ_CONFIG"); envConfig && *envConfig) {
        return std::string(envConfig);
    }
    if (fs::exists("mdaq.conf"))       return fs::absolute("mdaq.conf").string();
    if (fs::exists("../mdaq.conf"))    return fs::absolute("../mdaq.conf").string();
    if (fs::exists("../../mdaq.conf")) return fs::absolute("../../mdaq.conf").string();

#ifdef _WIN32
    const fs::path exeDirConfig = fs::path(QCoreApplication::applicationDirPath().toStdWString()) / "mdaq.conf";
#else
    const fs::path exeDirConfig = fs::path(QCoreApplication::applicationDirPath().toStdString()) / "mdaq.conf";
#endif
    if (fs::exists(exeDirConfig))      return fs::absolute(exeDirConfig).string();

    return fs::absolute("mdaq.conf").string();
}

}

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("mdaq");
    app.setOrganizationName("mdaq");
    app.setApplicationVersion(QStringLiteral(MDAQ_VERSION_STRING));
    QQuickStyle::setStyle("Basic");

    const mdaq::RuntimeConfig config = mdaq::ConfigLoader::loadOrCreateDefault(locateConfigPath());
    DashboardController controller(config);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("dashboard", &controller);

    const QUrl mainQmlUrl(QStringLiteral("qrc:/qt/qml/MdaqUi/Main.qml"));
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection
    );
    engine.load(mainQmlUrl);

    return app.exec();
}
