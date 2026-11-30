//----------------------------------------------------------------------------------------------------------------------
/// \file settings.cpp
/// \brief Сохранение языка и раскладки при переходе на имя приложения в нижнем регистре

#include "settings.hpp"

#include "io/source.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace myhexeditor
{
namespace Gui
{

void migrateSettings()
{
    QSettings current;
    const QFileInfo target(current.fileName());
    bool changed = false;
    for( const auto &directory : caseVariants(target.absolutePath().toStdString()) ) {
        const auto expected = QDir(QString::fromStdString(directory)).filePath(target.fileName()).toStdString();
        for( const auto &path : caseVariants(expected) ) {
            const auto filename = QString::fromStdString(path);
            if( filename == target.absoluteFilePath() || !QFileInfo(filename).isFile() ) {
                continue;
            }
            QSettings previous(filename, QSettings::IniFormat);
            const auto keys = previous.allKeys();
            if( previous.status() != QSettings::NoError ) {
                continue;
            }
            for( const auto &key : keys ) {
                if( !current.contains(key) ) {
                    current.setValue(key, previous.value(key));
                    changed = true;
                }
            }
        }
    }
    if( changed ) {
        current.sync();
        if( current.status() != QSettings::NoError ) {
            throw Error("Cannot migrate GUI settings to: " + current.fileName().toStdString());
        }
    }
}

} // namespace Gui
} // namespace myhexeditor
