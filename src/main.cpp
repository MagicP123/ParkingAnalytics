#include "parking/ui/MainWindow.hpp"

#include <QApplication>
#include <QString>

#include <iostream>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("ParkingAnalytics"));
    QApplication::setOrganizationName(QStringLiteral("ParkingAnalytics"));
    app.setStyle(QStringLiteral("Fusion"));

    QString configPath;
    for (int i = 1; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
        if (argument == QStringLiteral("--help") || argument == QStringLiteral("-h")) {
            std::cout << "ParkingAnalytics GUI\n"
                      << "Usage: parking_analytics [--config path/to/app.yaml]\n";
            return 0;
        }
        if (argument == QStringLiteral("--config") && i + 1 < argc) {
            configPath = QString::fromLocal8Bit(argv[++i]);
        }
    }

    parking::ui::MainWindow window(configPath);
    window.show();
    return app.exec();
}
