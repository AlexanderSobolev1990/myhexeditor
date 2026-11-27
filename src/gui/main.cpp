//----------------------------------------------------------------------------------------------------------------------
/// \file main.cpp
/// \brief Запуск графического редактора и предложение восстановить аварийные сессии

#include "main_window.hpp"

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
        std::cout << "myHexEditor " MYHEXEDITOR_VERSION "\n";
        return 0;
    }
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("myHexEditor");
    QCoreApplication::setApplicationName("myHexEditor");
    QCoreApplication::setApplicationVersion(MYHEXEDITOR_VERSION);
    QIcon icon;
    for( int size : {16, 24, 32, 48, 64, 128, 256, 512} ) {
        icon.addFile(QString(":/icons/myhexeditor_%1.png").arg(size));
    }
    QApplication::setWindowIcon(QIcon::fromTheme("myhexeditor", icon));
    QCommandLineParser parser;
    parser.setApplicationDescription("myHexEditor — binary file editor");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption readOnly({"r", "read-only"}, "Open files read-only");
    parser.addOption(readOnly);
    parser.addPositionalArgument("files", "Files to open", "[files...]");
    parser.process(app);
    try {
        MyHexEditor::Gui::MainWindow window;
        for( const auto &path : parser.positionalArguments() ) {
            window.openPath(path, parser.isSet(readOnly));
        }
        window.show();
        QTimer::singleShot(100, &window, [&window] {
            for( const auto &session : MyHexEditor::recoverySessions() ) {
                const auto answer =
                    QMessageBox::question(&window, "myHexEditor",
                                          QString::fromUtf8("Найдена аварийная сессия / Recovery session found:\n") +
                                              QString::fromStdString(session) + "\nRestore?",
                                          QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
                if( answer == QMessageBox::Yes ) {
                    try {
                        window.openRecovered(MyHexEditor::Document::recover(session));
                    } catch( const std::exception &error ) {
                        QMessageBox::critical(&window, "myHexEditor", QString::fromUtf8(error.what()));
                    }
                }
            }
        });
        return app.exec();
    } catch( const std::exception &error ) {
        QMessageBox::critical(nullptr, "myHexEditor", QString::fromUtf8(error.what()));
        return 2;
    }
}
