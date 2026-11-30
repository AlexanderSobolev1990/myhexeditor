//----------------------------------------------------------------------------------------------------------------------
/// \file main.cpp
/// \brief Запуск графического редактора и предложение восстановить аварийные сессии

#include "main_window.hpp"
#include "settings.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>
#include <iostream>

int main(int argc, char **argv)
{
    if( argc == 2 && std::string(argv[1]) == "--version" ) {
        std::cout << "myhexeditor " MYHEXEDITOR_VERSION "\n";
        return 0;
    }
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("myhexeditor");
    QCoreApplication::setApplicationName("myhexeditor");
    QCoreApplication::setApplicationVersion(MYHEXEDITOR_VERSION);
    QIcon icon;
    for( int size : {16, 24, 32, 48, 64, 128, 256, 512} ) {
        icon.addFile(QString(":/icons/myhexeditor_%1.png").arg(size));
    }
    QApplication::setWindowIcon(QIcon::fromTheme("myhexeditor", icon));
    QCommandLineParser parser;
    parser.setApplicationDescription("myhexeditor — binary file editor");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption readOnly({"r", "read-only"}, "Open files read-only (default)");
    parser.addOption(readOnly);
    parser.addPositionalArgument("files", "Files to open", "[files...]");
    parser.process(app);
    try {
        myhexeditor::Gui::migrateSettings();
        myhexeditor::Gui::MainWindow window;
        for( const auto &path : parser.positionalArguments() ) {
            window.openPath(path);
        }
        window.show();
        QTimer::singleShot(100, &window, [&window] {
            for( const auto &session : myhexeditor::recoverySessions() ) {
                const auto answer =
                    QMessageBox::question(&window, "myhexeditor",
                                          QString::fromUtf8("Найдена аварийная сессия / Recovery session found:\n") +
                                              QString::fromStdString(session) + "\nRestore?",
                                          QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
                if( answer == QMessageBox::Yes ) {
                    try {
                        window.openRecovered(myhexeditor::Document::recover(session));
                    } catch( const std::exception &error ) {
                        QMessageBox::critical(&window, "myhexeditor", QString::fromUtf8(error.what()));
                    }
                }
            }
        });
        return app.exec();
    } catch( const std::exception &error ) {
        QMessageBox::critical(nullptr, "myhexeditor", QString::fromUtf8(error.what()));
        return 2;
    }
}
