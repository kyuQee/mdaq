#include "DashboardController.hpp"
#include "mdaq/ConfigLoader.hpp"
#include "mdaq_version.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("mdaq");
    app.setOrganizationName("mdaq");
    app.setApplicationVersion(QStringLiteral(MDAQ_VERSION_STRING));
    QQuickStyle::setStyle("Basic");

    const std::string configPath = mdaq::ConfigLoader::resolveDefaultConfigPath(
        QCoreApplication::applicationFilePath().toStdString()
    );
    const mdaq::RuntimeConfig config = mdaq::ConfigLoader::loadOrCreateDefault(configPath);
    DashboardController controller(config, configPath);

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
