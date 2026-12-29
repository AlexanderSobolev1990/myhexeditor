//----------------------------------------------------------------------------------------------------------------------
/// \file test_gui.cpp
/// \brief Проверки ввода, 64-битной навигации и фонового сохранения настоящего GUI

#include "gui/main_window.hpp"
#include "gui/settings.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>

#include <fcntl.h>
#include <unistd.h>

using namespace myhexeditor;
using namespace myhexeditor::Gui;

class GuiTests final : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir settingsDirectory_;

    static QPoint bytePoint(HexView &view, int byte, bool ascii = false, int columns = 16)
    {
        const int width = view.fontMetrics().horizontalAdvance(QLatin1Char('0'));
        const int line = view.fontMetrics().height() + 4;
        const int column = byte % columns;
        const int x = ascii ? (20 + columns * 3 + columns / 8 + column) * width + width / 2
                            : (20 + column * 3 + column / 8) * width;
        return {x - view.horizontalScrollBar()->value(), (byte / columns + 1) * line + line / 2};
    }
    static void mouse(HexView &view, QEvent::Type type, QPoint point, Qt::KeyboardModifiers modifiers = {})
    {
        QMouseEvent event(type, point, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
        QApplication::sendEvent(view.viewport(), &event);
    }
    static void confirmSave(MainWindow &window)
    {
        QTimer::singleShot(0, &window, [] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QTest::mouseClick(dialog->button(QMessageBox::Save), Qt::LeftButton);
        });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(settingsDirectory_.isValid());
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setOrganizationName("myhexeditor-tests");
        QCoreApplication::setApplicationName("myhexeditor-tests");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsDirectory_.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory_.path());
        QSettings().clear();
    }
    void init()
    {
        QSettings().clear();
    }
    void toolbarIsFixedAndRestoresAtTheTop_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("bottom-and-hidden") << false;
        QTest::newRow("detached-and-hidden") << true;
    }
    void toolbarIsFixedAndRestoresAtTheTop()
    {
        QFETCH(bool, floating);
        {
            MainWindow oldWindow;
            auto *toolbar = oldWindow.findChild<QToolBar *>("mainToolbar");
            QVERIFY(toolbar);
            toolbar->setMovable(true);
            toolbar->setFloatable(true);
            toolbar->setAllowedAreas(Qt::AllToolBarAreas);
            if( floating ) {
                oldWindow.show();
                toolbar->setWindowFlags(Qt::Tool);
                toolbar->show();
                QCoreApplication::processEvents();
                QVERIFY(toolbar->isFloating());
            } else {
                oldWindow.addToolBar(Qt::BottomToolBarArea, toolbar);
            }
            oldWindow.addDockWidget(Qt::RightDockWidgetArea, oldWindow.findChild<QDockWidget *>("searchDock"));
            toolbar->hide();
            QSettings().setValue("layout", oldWindow.saveState(1));
        }
        MainWindow window;
        window.show();
        auto *toolbar = window.findChild<QToolBar *>("mainToolbar");
        QVERIFY(toolbar && toolbar->isVisible());
        QVERIFY(!toolbar->isMovable() && !toolbar->isFloatable() && !toolbar->isFloating());
        QCOMPARE(toolbar->allowedAreas(), Qt::ToolBarAreas(Qt::TopToolBarArea));
        QCOMPARE(window.toolBarArea(toolbar), Qt::TopToolBarArea);
        QCOMPARE(window.dockWidgetArea(window.findChild<QDockWidget *>("searchDock")), Qt::RightDockWidgetArea);
        QStringList commands;
        for( auto *action : toolbar->actions() ) {
            if( !action->objectName().isEmpty() ) {
                commands.push_back(action->objectName());
            }
        }
        QCOMPARE(commands, QStringList({"actionSave", "actionUndo", "actionRedo"}));
        for( const auto *name : {"actionNew", "actionOpen", "actionGoto"} ) {
            auto *action = window.findChild<QAction *>(name);
            QVERIFY(action && !action->shortcut().isEmpty());
            QVERIFY(!toolbar->actions().contains(action));
        }
        QVERIFY(window.close());
        MainWindow reopened;
        toolbar = reopened.findChild<QToolBar *>("mainToolbar");
        QCOMPARE(reopened.toolBarArea(toolbar), Qt::TopToolBarArea);
        QVERIFY(!toolbar->isMovable() && !toolbar->isFloatable() && !toolbar->isFloating());
    }
    void modificationIndicatorsAndActionsFollowTheSavedState()
    {
        QSettings().setValue("language", "en");
        QTemporaryDir directory;
        const auto path = directory.filePath("state.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("AB");
        file.close();
        MainWindow window;
        window.openPath(path);
        window.show();
        auto *view = window.currentView();
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        auto *status = window.findChild<QLabel *>("modificationStatus");
        auto *save = window.findChild<QAction *>("actionSave");
        auto *saveAs = window.findChild<QAction *>("actionSaveAs");
        auto *undo = window.findChild<QAction *>("actionUndo");
        auto *redo = window.findChild<QAction *>("actionRedo");
        QVERIFY(tabs && status && save && saveAs && undo && redo);
        QCOMPARE(tabs->tabText(0), QString("state.bin"));
        QCOMPARE(status->text(), QString("Unmodified"));
        QVERIFY(!window.isWindowModified());
        QVERIFY(!save->isEnabled() && !undo->isEnabled() && !redo->isEnabled());
        QVERIFY(saveAs->isEnabled());
        view->setReadOnly(false);
        QTest::keyClicks(view, "4");
        QVERIFY(!window.isWindowModified() && !undo->isEnabled());
        QTest::keyClicks(view, "1");
        QVERIFY(!window.isWindowModified() && !undo->isEnabled());
        QCOMPARE(view->revision(), std::uint64_t(0));
        view->setCursor(0);
        QTest::keyClicks(view, "58");
        QVERIFY(window.isWindowModified());
        QCOMPARE(tabs->tabText(0), QString("state.bin *"));
        QVERIFY(window.windowTitle().contains("state.bin[*]"));
        QCOMPARE(status->text(), QString("Data modified"));
        QVERIFY(save->isEnabled() && undo->isEnabled() && !redo->isEnabled());
        window.statusBar()->showMessage("Search finished");
        QCoreApplication::processEvents();
        QVERIFY(status->isVisible());
        view->setReadOnly(true);
        QVERIFY(window.isWindowModified());
        QVERIFY(!save->isEnabled() && !undo->isEnabled() && !redo->isEnabled());
        QVERIFY(saveAs->isEnabled());
        view->setReadOnly(false);
        confirmSave(window);
        save->trigger();
        QVERIFY(window.busy());
        QVERIFY(!save->isEnabled() && !undo->isEnabled() && !redo->isEnabled() && !saveAs->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QVERIFY(!window.isWindowModified() && !save->isEnabled());
        QVERIFY(undo->isEnabled() && !redo->isEnabled() && saveAs->isEnabled());
        QCOMPARE(status->text(), QString("Unmodified"));
        undo->trigger();
        QVERIFY(window.isWindowModified() && save->isEnabled() && redo->isEnabled());
        QVERIFY(view->snapshot().read(0, 2) == Bytes({0x41, 0x42}));
        redo->trigger();
        QVERIFY(!window.isWindowModified() && !save->isEnabled());
        undo->trigger();
        window.findChild<QAction *>("actionNew")->trigger();
        QVERIFY(!window.isWindowModified() && !save->isEnabled());
        QCOMPARE(tabs->tabText(0), QString("state.bin *"));
        tabs->setCurrentWidget(view);
        QVERIFY(window.isWindowModified() && save->isEnabled() && redo->isEnabled());
        redo->trigger();
        QVERIFY(window.close());
    }
    void emptyHistoryAndIdenticalEditsLeaveAnnotationsAndRevisionUnchanged()
    {
        auto document = std::make_shared<Document>();
        document->replace(0, 0, {0x41, 0x42, 0x43});
        HexView view(document);
        view.setReadOnly(false);
        view.annotations = {{1, 3, "range", "#abcdef"}};
        view.markAnnotationsModified(false);
        QSignalSpy changes(&view, &HexView::changed);
        QSignalSpy annotationChanges(&view, &HexView::annotationsChanged);
        const auto revision = view.revision();
        view.redo();
        view.edit(1, 1, {0x42});
        view.patternEdit(0, 3, 3, {0x41, 0x42, 0x43});
        view.snapshotEdit(0, 3, view.snapshot());
        view.analyzedEdit(view.snapshot(), view.annotations);
        QCOMPARE(view.revision(), revision);
        QCOMPARE(changes.count(), 0);
        QCOMPARE(annotationChanges.count(), 0);
        QVERIFY(!view.annotationsDirty());
        QCOMPARE(view.annotations.at(0).begin, Offset(1));
        QCOMPARE(view.annotations.at(0).end, Offset(3));
        view.edit(0, 0, {0xff});
        QVERIFY(view.annotationsDirty());
        view.undo();
        QVERIFY(!view.annotationsDirty());
        view.redo();
        view.markAnnotationsModified(false);
        view.undo();
        QVERIFY(view.annotationsDirty());
        view.redo();
        QVERIFY(!view.annotationsDirty());

        HexView empty(std::make_shared<Document>());
        empty.setReadOnly(false);
        QSignalSpy emptyChanges(&empty, &HexView::changed);
        empty.undo();
        empty.redo();
        QCOMPARE(empty.revision(), std::uint64_t(0));
        QCOMPARE(emptyChanges.count(), 0);
        QVERIFY(!empty.annotationsDirty());
        empty.markAnnotationsRecovered();
        QVERIFY(empty.annotationsDirty());
        empty.reload(false);
        QVERIFY(empty.annotationsDirty());
        empty.markAnnotationsModified(false);
        QVERIFY(!empty.annotationsDirty());

        HexView lateAnnotation(std::make_shared<Document>());
        lateAnnotation.setReadOnly(false);
        lateAnnotation.edit(0, 0, {0x41});
        lateAnnotation.annotations = {{0, 1, "added after editing", "#abcdef"}};
        lateAnnotation.markAnnotationsModified();
        QSignalSpy problems(&lateAnnotation, &HexView::problem);
        lateAnnotation.undo();
        QCOMPARE(problems.count(), 0);
        QVERIFY(lateAnnotation.annotations.empty());
        QVERIFY(!lateAnnotation.document()->dirty() && !lateAnnotation.annotationsDirty());
        lateAnnotation.redo();
        QCOMPARE(lateAnnotation.annotations.size(), std::size_t(1));
        QVERIFY(lateAnnotation.annotationsDirty());
    }
    void encodingSelectionTracksEachTabWithoutChangingTheDefault()
    {
        MainWindow window;
        auto *encoding = window.findChild<QComboBox *>("documentEncoding");
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(encoding && tabs);
        auto *first = window.currentView();
        encoding->setCurrentText("Windows-1251");
        window.findChild<QAction *>("actionNew")->trigger();
        auto *second = window.currentView();
        encoding->setCurrentText("UTF-8");
        tabs->setCurrentWidget(first);
        QCOMPARE(encoding->currentText(), QString("Windows-1251"));
        QVERIFY(first->encodeText(QString::fromUtf8("Я")) == Bytes({0xdf}));
        QCOMPARE(QSettings().value("encoding").toString(), QString("UTF-8"));
        tabs->setCurrentWidget(second);
        QCOMPARE(encoding->currentText(), QString("UTF-8"));
        QVERIFY(second->encodeText(QString::fromUtf8("Я")) == Bytes({0xd0, 0xaf}));
        tabs->setCurrentWidget(first);
        window.findChild<QAction *>("actionNew")->trigger();
        QCOMPARE(window.currentView()->encoding(), QByteArray("UTF-8"));
        QVERIFY(!first->document()->dirty() && !second->document()->dirty());
        QVERIFY(window.close());
    }
    void annotationsHaveAnIndependentIndicatorAndExportState()
    {
        QSettings().setValue("language", "en");
        QTemporaryDir directory;
        const auto path = directory.filePath("annotations.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("AB");
        file.close();
        exportTags((path + ".tags").toStdString(), path.toStdString(), {{0, 1, "saved", "#abcdef"}});
        MainWindow window;
        window.openPath(path);
        window.show();
        auto *view = window.currentView();
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        auto *tagStatus = window.findChild<QLabel *>("annotationStatus");
        QVERIFY(tabs && tagStatus && !view->annotationsDirty());
        view->setReadOnly(false);
        view->undo();
        QVERIFY(!view->annotationsDirty());
        view->annotations.push_back({1, 2, "new", "#123456"});
        view->markAnnotationsModified();
        QVERIFY(!window.isWindowModified() && !view->document()->dirty());
        QVERIFY(tagStatus->isVisible());
        QCOMPARE(tabs->tabText(0), QString("annotations.bin [TAG*]"));
        QCOMPARE(window.findChild<QLabel *>("modificationStatus")->text(), QString("Unmodified"));
        QVERIFY(!window.findChild<QAction *>("actionSave")->isEnabled());
        const auto output = directory.filePath("exported.tags");
        QTimer::singleShot(0, &window, [output] {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->selectFile(output);
            QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
        });
        window.findChild<QAction *>("actionExportTags")->trigger();
        QVERIFY(QFile::exists(output));
        QVERIFY(!view->annotationsDirty() && !tagStatus->isVisible());
        QCOMPARE(tabs->tabText(0), QString("annotations.bin"));
        QCOMPARE(importTags(output.toStdString(), 2).size(), std::size_t(2));
        QVERIFY(window.close());
    }
    void undoingDataAndAnnotationsInvalidatesBothCheckpoints()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("checkpoint.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("AB");
        file.close();
        exportTags((path + ".tags").toStdString(), path.toStdString(), {{0, 1, "saved", "#abcdef"}});
        MainWindow window;
        window.openPath(path);
        auto *view = window.currentView();
        const auto session = QString::fromStdString(view->document()->sessionPath());
        view->setReadOnly(false);
        view->edit(0, 0, {0xff});
        QVERIFY(view->document()->dirty() && view->annotationsDirty());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(session + "/annotations.tags"), 5000);
        QVERIFY(QFile::exists(session + "/recovery.bin"));
        view->undo();
        QVERIFY(!view->document()->dirty() && !view->annotationsDirty());
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(session + "/recovery.bin"), 5000);
        QVERIFY(!QFile::exists(session + "/annotations.tags"));
        QVERIFY(view->snapshot().read(0, 2) == Bytes({0x41, 0x42}));
        QVERIFY(window.close());
    }
    void newEmptyDocumentCanBeSavedWithoutCreatingHistory()
    {
        QSettings().setValue("language", "en");
        QTemporaryDir directory;
        const auto path = directory.filePath("empty.bin");
        MainWindow window;
        auto *view = window.currentView();
        view->setReadOnly(false);
        auto *save = window.findChild<QAction *>("actionSave");
        QVERIFY(save->isEnabled() && !window.isWindowModified());
        QCOMPARE(window.findChild<QLabel *>("modificationStatus")->text(), QString("New file"));
        QTimer::singleShot(0, &window, [path] {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->selectFile(path);
            QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
        });
        save->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QVERIFY(QFile::exists(path));
        QCOMPARE(QFileInfo(path).size(), qint64(0));
        QCOMPARE(QString::fromStdString(view->document()->path()), path);
        QVERIFY(!view->document()->canUndo() && !window.isWindowModified() && !save->isEnabled());
        QCOMPARE(window.findChild<QLabel *>("modificationStatus")->text(), QString("Unmodified"));
        QVERIFY(window.close());
    }
    void replacementWithoutMatchesDoesNotCreateAnEdit()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("no-matches.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("AB");
        file.close();
        MainWindow window;
        window.openPath(path);
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->annotations = {{0, 1, "saved", "#abcdef"}};
        view->markAnnotationsModified(false);
        window.findChild<QLineEdit *>("searchPattern")->setText("FF");
        window.findChild<QLineEdit *>("replacementPattern")->setText("00");
        QTimer::singleShot(0, &window, [] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QTest::mouseClick(dialog->button(QMessageBox::Yes), Qt::LeftButton);
        });
        window.findChild<QAction *>("actionReplaceAll")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QVERIFY(!view->document()->dirty() && !view->document()->canUndo());
        QVERIFY(!view->annotationsDirty() && !window.isWindowModified());
        QCOMPARE(view->revision(), std::uint64_t(0));
        QVERIFY(window.close());
    }
    void failedSaveKeepsTheModificationIndicator()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("external.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("AB");
        file.close();
        MainWindow window;
        window.openPath(path);
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->edit(0, 1, {0xff});
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("external change");
        file.close();
        bool reported = false;
        QTimer::singleShot(0, &window, [&reported] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog && dialog->icon() == QMessageBox::Question);
            QTest::mouseClick(dialog->button(QMessageBox::Save), Qt::LeftButton);
            QTimer::singleShot(0, [&reported] {
                auto *error = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(error && error->icon() == QMessageBox::Critical);
                reported = true;
                error->accept();
            });
        });
        window.findChild<QAction *>("actionSave")->trigger();
        QVERIFY(reported && !window.busy());
        QVERIFY(view->document()->dirty() && window.isWindowModified());
        QVERIFY(window.findChild<QAction *>("actionSave")->isEnabled());
    }
    void settingsSurviveApplicationCaseChange()
    {
        const QFileInfo target(QSettings().fileName());
        QDir parent = target.dir();
        QVERIFY(parent.cdUp());
        const auto previousDirectory = parent.filePath(target.dir().dirName().toUpper());
        const auto previousFile = QDir(previousDirectory).filePath(target.fileName().toUpper());
        QSettings previous(previousFile, QSettings::IniFormat);
        previous.setValue("language", "ru");
        previous.setValue("encoding", "KOI8-R");
        const QByteArray layout("saved-layout");
        previous.setValue("layout", layout);
        previous.sync();
        QCOMPARE(previous.status(), QSettings::NoError);
        {
            QSettings current;
            current.setValue("encoding", "UTF-8");
            current.sync();
        }
        migrateSettings();
        {
            QSettings current;
            QCOMPARE(current.value("language").toString(), QString("ru"));
            QCOMPARE(current.value("encoding").toString(), QString("UTF-8"));
            QCOMPARE(current.value("layout").toByteArray(), layout);
        }
        previous.setValue("language", "en");
        previous.sync();
        migrateSettings();
        QCOMPARE(QSettings().value("language").toString(), QString("ru"));
        QVERIFY(QFile::exists(previousFile));
    }
    void newDocumentsStartReadOnly()
    {
        MainWindow window;
        window.show();
        auto *edit = window.findChild<QCheckBox *>("editMode");
        auto *create = window.findChild<QAction *>("actionNew");
        auto *close = window.findChild<QAction *>("actionClose");
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(edit && create && close && tabs);
        auto *first = window.currentView();
        QVERIFY(window.windowTitle().endsWith(QString::fromUtf8("[*] — myhexeditor")));
        QVERIFY(first->readOnly());
        QVERIFY(!edit->isChecked());
        QVERIFY(edit->styleSheet().isEmpty());
        QTest::keyClicks(first, "FF");
        QVERIFY(!first->document()->dirty());
        QCOMPARE(first->snapshot().size(), Offset(0));
        QTest::mouseClick(edit, Qt::LeftButton);
        QVERIFY(!first->readOnly());
        QVERIFY(edit->styleSheet().contains("#d02020"));
        QTest::keyClicks(first, "A5");
        QVERIFY(first->snapshot().read(0, 1) == Bytes({0xa5}));
        create->trigger();
        auto *second = window.currentView();
        QCOMPARE(tabs->count(), 2);
        QVERIFY(second->readOnly());
        QVERIFY(!edit->isChecked());
        QVERIFY(edit->styleSheet().isEmpty());
        QTest::keyClick(second, Qt::Key_Tab);
        QCOMPARE(window.currentView(), first);
        QVERIFY(edit->isChecked());
        QVERIFY(edit->styleSheet().contains("#d02020"));
        QTest::keyClick(first, Qt::Key_Tab, Qt::ShiftModifier);
        QCOMPARE(window.currentView(), second);
        QVERIFY(!edit->isChecked());
        close->trigger();
        QCOMPARE(window.currentView(), first);
        first->undo();
        QVERIFY(!first->document()->dirty());
        close->trigger();
        QCOMPARE(tabs->count(), 1);
        QVERIFY(window.currentView()->readOnly());
        QVERIFY(!edit->isChecked());
        QVERIFY(window.windowTitle().endsWith(QString::fromUtf8("[*] — myhexeditor")));
        QVERIFY(window.close());
    }
    void analysisPanelsStartOnTheLeft()
    {
        MainWindow window;
        window.show();
        auto *search = window.findChild<QDockWidget *>("searchDock");
        auto *details = window.findChild<QDockWidget *>("detailsDock");
        QVERIFY(search && details);
        QCOMPARE(window.dockWidgetArea(search), Qt::LeftDockWidgetArea);
        QCOMPARE(window.dockWidgetArea(details), Qt::LeftDockWidgetArea);
        QVERIFY(search->geometry().top() < details->geometry().top());
        QCOMPARE(window.corner(Qt::BottomLeftCorner), Qt::LeftDockWidgetArea);
    }
    void migrateSavedRightHandLayout()
    {
        {
            MainWindow oldWindow;
            auto *search = oldWindow.findChild<QDockWidget *>("searchDock");
            auto *details = oldWindow.findChild<QDockWidget *>("detailsDock");
            oldWindow.addDockWidget(Qt::RightDockWidgetArea, search);
            oldWindow.addDockWidget(Qt::RightDockWidgetArea, details);
            QSettings().setValue("layout", oldWindow.saveState());
        }
        MainWindow window;
        auto *search = window.findChild<QDockWidget *>("searchDock");
        auto *details = window.findChild<QDockWidget *>("detailsDock");
        QCOMPARE(window.dockWidgetArea(search), Qt::LeftDockWidgetArea);
        QCOMPARE(window.dockWidgetArea(details), Qt::LeftDockWidgetArea);
        QVERIFY(window.close());
        MainWindow reopened;
        QCOMPARE(reopened.dockWidgetArea(reopened.findChild<QDockWidget *>("searchDock")), Qt::LeftDockWidgetArea);
        QCOMPARE(reopened.dockWidgetArea(reopened.findChild<QDockWidget *>("detailsDock")), Qt::LeftDockWidgetArea);
    }
    void interpreterTableTracksCursorAndEdits()
    {
        MainWindow window;
        window.show();
        auto *table = window.findChild<QTableWidget *>("dataInterpreter");
        auto *endian = window.findChild<QComboBox *>("interpreterEndian");
        auto *positive = window.findChild<QCheckBox *>("interpreterUnsigned");
        auto *tabs = window.findChild<QTabWidget *>("analysisTabs");
        auto *assembly = window.findChild<QPlainTextEdit *>("disassembler");
        QVERIFY(table && endian && positive && tabs && assembly);
        QCOMPARE(table->rowCount(), 10);
        QCOMPARE(table->columnCount(), 2);
        QCOMPARE(table->editTriggers(), QAbstractItemView::EditTriggers(QAbstractItemView::NoEditTriggers));
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->edit(0, 0, {0x80, 0x00, 0x00, 0x3f, 0x90, 0xc3, 0xff, 0xff});
        view->setCursor(0);
        QCOMPARE(table->item(0, 1)->text(), QString("10000000"));
        QCOMPARE(table->item(2, 1)->text(), QString("-128"));
        QCOMPARE(table->item(3, 1)->text(), QString("128"));
        positive->setChecked(true);
        QCOMPARE(table->item(2, 1)->text(), QString("128"));
        endian->setCurrentIndex(1);
        QCOMPARE(table->item(3, 1)->text(), QString("32768"));
        positive->setChecked(false);
        QCOMPARE(table->item(3, 1)->text(), QString("-32768"));
        view->edit(0, 1, {0x41});
        view->setCursor(0);
        QCOMPARE(table->item(1, 1)->text(), QString("A"));
        view->undo();
        view->setCursor(0);
        QCOMPARE(table->item(0, 1)->text(), QString("10000000"));
        view->setCursor(4);
        QVERIFY(assembly->toPlainText().contains("ret"));
        tabs->setCurrentIndex(1);
        QCOMPARE(tabs->currentWidget(), static_cast<QWidget *>(assembly));
        QVERIFY(assembly->isReadOnly());
        tabs->setCurrentIndex(0);
        view->setCursor(7);
        QCOMPARE(table->item(0, 1)->text(), QString("11111111"));
        QCOMPARE(table->item(3, 1)->text(), QString::fromUtf8("—"));
        QCOMPARE(table->item(7, 1)->text(), QString::fromUtf8("—"));
        view->setCursor(8);
        for( int row = 0; row < table->rowCount(); ++row ) {
            QCOMPARE(table->item(row, 1)->text(), QString::fromUtf8("—"));
        }
        view->setCursor(0);
        table->setCurrentCell(2, 1);
        table->setFocus();
        QApplication::clipboard()->clear();
        QTest::keyClick(table, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), QString("-128"));
    }
    void unixTimeUsesSelectedBytesAndUtc()
    {
        MainWindow window;
        window.show();
        auto *table = window.findChild<QTableWidget *>("dataInterpreter");
        auto *endian = window.findChild<QComboBox *>("interpreterEndian");
        auto *positive = window.findChild<QCheckBox *>("interpreterUnsigned");
        QVERIFY(table && endian && positive);
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->edit(0, 0, {0xff, 0, 0, 0, 0, 1, 0, 0, 0, 0x77});
        view->select(1, 4);
        QCOMPARE(table->item(8, 1)->text(), QString("1970-01-01 00:00:00 UTC"));
        QCOMPARE(table->item(9, 1)->text(), QString::fromUtf8("—"));
        view->select(1, 8);
        QCOMPARE(table->item(9, 1)->text(), QString("2106-02-07 06:28:16 UTC"));
        view->setCursor(5);
        view->setCursor(1, true); // Обратное выделение использует ту же левую границу.
        QCOMPARE(table->item(8, 1)->text(), QString("1970-01-01 00:00:00 UTC"));
        QCOMPARE(table->item(9, 1)->text(), QString::fromUtf8("—"));
        view->edit(1, 4, {0, 0, 0, 1});
        view->select(1, 4);
        endian->setCurrentIndex(1);
        QCOMPARE(table->item(8, 1)->text(), QString("1970-01-01 00:00:01 UTC"));
        view->edit(1, 4, {0xff, 0xff, 0xff, 0xff});
        view->select(1, 4);
        QCOMPARE(table->item(8, 1)->text(), QString("1969-12-31 23:59:59 UTC"));
        positive->setChecked(true);
        QCOMPARE(table->item(8, 1)->text(), QString("2106-02-07 06:28:15 UTC"));
        view->edit(1, 8, Bytes(8, 0xff));
        view->select(1, 8);
        QVERIFY(!table->item(9, 1)->data(Qt::UserRole).toBool());
        QVERIFY(!table->item(9, 1)->text().isEmpty());
        QVERIFY(table->item(9, 1)->text() != QString::fromUtf8("—"));
        view->select(1, 3);
        QCOMPARE(table->item(8, 1)->text(), QString::fromUtf8("—"));
        view->setCursor(5);
        QCOMPARE(table->item(8, 1)->text(), QString("2106-02-07 06:28:15 UTC"));
    }
    void hexInputIsOneUndoStep()
    {
        auto document = std::make_shared<Document>();
        HexView view(document);
        view.setReadOnly(false);
        view.resize(900, 400);
        view.show();
        view.setFocus();
        QTest::keyClicks(&view, "A");
        QVERIFY(!document->dirty());
        QTest::keyClicks(&view, "F");
        QCOMPARE(document->size(), Offset(1));
        QVERIFY(document->snapshot().read(0, 1) == Bytes({0xaf}));
        view.undo();
        QCOMPARE(document->size(), Offset(0));
        view.redo();
        QCOMPARE(document->size(), Offset(1));
        view.setReadOnly(true);
        QTest::keyClicks(&view, "FF");
        QCOMPARE(document->size(), Offset(1));
        view.setReadOnly(false);
        view.setCursor(0);
        view.setInsertMode(true);
        QTest::keyClicks(&view, "01");
        QVERIFY(document->snapshot().read(0, 2) == Bytes({1, 0xaf}));
        view.select(0, 2);
        QTest::keyClicks(&view, "FF");
        QVERIFY(document->snapshot().read(0, 1) == Bytes({0xff}));
    }
    void unicodeTextUsesSelectedEncoding()
    {
        auto document = std::make_shared<Document>();
        HexView view(document);
        view.setReadOnly(false);
        view.show();
        view.setFocus();
        view.setEncoding("Windows-1251");
        QTest::keyClick(&view, Qt::Key_F6);
        QKeyEvent event(QEvent::KeyPress, 0, Qt::NoModifier, QString::fromUtf8("Я"));
        QApplication::sendEvent(&view, &event);
        QVERIFY(document->snapshot().read(0, 1) == Bytes({0xdf}));
    }
    void addressesBeyondTerabyte()
    {
        auto document = std::make_shared<Document>();
        document->fill(0, 0, 1024ULL * 1024 * 1024 * 1024 + 37, {0});
        HexView view(document);
        view.resize(900, 400);
        view.show();
        const auto at = document->size() - 1;
        view.setCursor(at);
        QCOMPARE(view.cursor(), at);
        QTest::keyClick(&view, Qt::Key_Left);
        QCOMPARE(view.cursor(), at - 1);
        view.select(at - 20, 20);
        QCOMPARE(view.selection().first, at - 20);
        QCOMPARE(view.selection().second, Offset(20));
        QVERIFY(!view.viewport()->grab().isNull());
    }
    void asynchronousSaveAndSearch()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("file.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("abab");
        file.close();
        MainWindow window;
        window.openPath(path);
        window.show();
        auto *view = window.currentView();
        auto *pattern = window.findChild<QLineEdit *>("searchPattern");
        QVERIFY(pattern);
        pattern->setText("61 62");
        auto *next = window.findChild<QAction *>("actionFindNext");
        QVERIFY(next);
        next->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QCOMPARE(view->selection().first, Offset(0));
        QCOMPARE(view->selection().second, Offset(2));
        next->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QCOMPARE(view->selection().first, Offset(2));
        next->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QCOMPARE(view->selection().first, Offset(0));
        view->setReadOnly(false);
        view->edit(0, 1, {0xff});
        auto *save = window.findChild<QAction *>("actionSave");
        QVERIFY(save);
        confirmSave(window);
        save->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QVERIFY(!view->document()->dirty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray::fromHex("ff626162"));
        file.close();
        view->undo();
        QVERIFY(view->snapshot().read(0, 4) == Bytes({'a', 'b', 'a', 'b'}));
        view->redo();
        QVERIFY(!view->document()->dirty());
        window.close();
    }
    void annotationsFollowHistoryAndSave()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("tagged.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("0123456789");
        file.close();
        MainWindow window;
        window.openPath(path);
        window.show();
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->annotations = {{2, 8, "range", "#abc123"}};
        view->edit(4, 2, {});
        QCOMPARE(view->annotations.at(0).begin, Offset(2));
        QCOMPARE(view->annotations.at(0).end, Offset(6));
        view->undo();
        QCOMPARE(view->annotations.at(0).end, Offset(8));
        view->redo();
        QCOMPARE(view->annotations.at(0).end, Offset(6));
        auto *save = window.findChild<QAction *>("actionSave");
        confirmSave(window);
        save->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QVERIFY(!view->document()->dirty());
        const auto session = QString::fromStdString(view->document()->sessionPath());
        QVERIFY(QFile::exists(session + "/recovery.bin"));
        const auto tags = importTags((session + "/annotations.tags").toStdString(), 8);
        QCOMPARE(tags.at(0).end, Offset(6));
        view->undo();
        QCOMPARE(view->annotations.at(0).end, Offset(8));
        view->redo();
        QCOMPARE(view->annotations.at(0).end, Offset(6));
        view->markAnnotationsModified(false);
        window.close();
    }
    void mouseSelectionIncludesBothBytes_data()
    {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("to");
        QTest::addColumn<bool>("ascii");
        for( bool ascii : {false, true} ) {
            for( const auto &pair : {std::make_pair(2, 5), std::make_pair(5, 2), std::make_pair(14, 17),
                                     std::make_pair(17, 14), std::make_pair(7, 8), std::make_pair(8, 7),
                                     std::make_pair(0, 63), std::make_pair(63, 0), std::make_pair(63, 63)} ) {
                const auto name = QString("%1-%2-%3").arg(ascii ? "ascii" : "hex").arg(pair.first).arg(pair.second);
                QTest::newRow(qPrintable(name)) << pair.first << pair.second << ascii;
            }
        }
    }
    void mouseSelectionIncludesBothBytes()
    {
        QFETCH(int, from);
        QFETCH(int, to);
        QFETCH(bool, ascii);
        auto document = std::make_shared<Document>();
        Bytes bytes(64);
        for( std::size_t i = 0; i < bytes.size(); ++i ) {
            bytes[i] = static_cast<std::uint8_t>(i);
        }
        document->replace(0, 0, bytes);
        HexView view(document);
        view.setReadOnly(true);
        view.resize(1600, 400);
        view.show();
        const auto first = bytePoint(view, from, ascii);
        const auto last = bytePoint(view, to, ascii) + (from == to ? QPoint(1, 0) : QPoint());
        mouse(view, QEvent::MouseButtonPress, first);
        QCOMPARE(view.selection().second, Offset(0));
        mouse(view, QEvent::MouseMove, last);
        mouse(view, QEvent::MouseButtonRelease, last);
        const auto selected = view.selection();
        QCOMPARE(selected.first, Offset(std::min(from, to)));
        QCOMPARE(selected.second, Offset(std::abs(to - from) + 1));
        const auto actual = view.snapshot().read(selected.first, static_cast<std::size_t>(selected.second));
        QCOMPARE(actual.front(), std::uint8_t(std::min(from, to)));
        QCOMPARE(actual.back(), std::uint8_t(std::max(from, to)));
    }
    void mouseSelectionChangesDirectionAndFinishesOnRelease()
    {
        auto document = std::make_shared<Document>();
        document->fill(0, 0, 19, {0});
        HexView view(document);
        view.resize(1200, 400);
        view.show();
        mouse(view, QEvent::MouseButtonPress, bytePoint(view, 5));
        mouse(view, QEvent::MouseMove, bytePoint(view, 2));
        QCOMPARE(view.selection().first, Offset(2));
        QCOMPARE(view.selection().second, Offset(4));
        mouse(view, QEvent::MouseMove, bytePoint(view, 8));
        QCOMPARE(view.selection().first, Offset(5));
        QCOMPARE(view.selection().second, Offset(4));
        mouse(view, QEvent::MouseMove, bytePoint(view, 5));
        QCOMPARE(view.selection().first, Offset(5));
        QCOMPARE(view.selection().second, Offset(1));
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 5));
        mouse(view, QEvent::MouseButtonPress, bytePoint(view, 2));
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 5));
        QCOMPARE(view.selection().second, Offset(4));
        mouse(view, QEvent::MouseButtonPress, bytePoint(view, 18));
        mouse(view, QEvent::MouseMove, bytePoint(view, 25));
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 25));
        QCOMPARE(view.selection().first, Offset(18));
        QCOMPARE(view.selection().second, Offset(1));
        mouse(view, QEvent::MouseButtonPress, bytePoint(view, 2));
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 2));
        QCOMPARE(view.cursor(), Offset(2));
        QCOMPARE(view.selection().second, Offset(0));
        mouse(view, QEvent::MouseButtonPress, bytePoint(view, 5), Qt::ShiftModifier);
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 5), Qt::ShiftModifier);
        QCOMPARE(view.selection().first, Offset(2));
        QCOMPARE(view.selection().second, Offset(4));
        view.select(0, 0);
        mouse(view, QEvent::MouseButtonPress, {10, 2});
        mouse(view, QEvent::MouseMove, bytePoint(view, 5));
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 5));
        QCOMPARE(view.selection().second, Offset(0));
    }
    void mouseSelectionBeyondTerabyteWithScroll()
    {
        const Offset base = 1024ULL * 1024 * 1024 * 1024;
        auto document = std::make_shared<Document>();
        document->fill(0, 0, base + 4096, {0});
        HexView view(document);
        view.setColumns(32);
        view.resize(600, 200);
        view.show();
        view.setCursor(base);
        view.scrollToOffset(base);
        view.horizontalScrollBar()->setValue(100);
        mouse(view, QEvent::MouseButtonPress, bytePoint(view, 5, false, 32));
        mouse(view, QEvent::MouseMove, bytePoint(view, 2, false, 32));
        mouse(view, QEvent::MouseButtonRelease, bytePoint(view, 2, false, 32));
        QCOMPARE(view.selection().first, base + 2);
        QCOMPARE(view.selection().second, Offset(4));
        auto empty = std::make_shared<Document>();
        HexView emptyView(empty);
        emptyView.resize(1200, 200);
        mouse(emptyView, QEvent::MouseButtonPress, bytePoint(emptyView, 0));
        mouse(emptyView, QEvent::MouseMove, bytePoint(emptyView, 5));
        mouse(emptyView, QEvent::MouseButtonRelease, bytePoint(emptyView, 5));
        QCOMPARE(emptyView.selection().second, Offset(0));
    }
    void tabsAndEditModeAreIndependent()
    {
        QTemporaryDir directory;
        const auto firstPath = directory.filePath("MixedCase.BIN"), secondPath = directory.filePath("second.bin");
        for( const auto &path : {firstPath, secondPath} ) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("0123456789");
        }
        MainWindow window;
        window.openPath(firstPath);
        window.show();
        QCOMPARE(window.windowTitle(), QString::fromUtf8("MixedCase.BIN[*] — myhexeditor"));
        auto *first = window.currentView();
        auto *edit = window.findChild<QCheckBox *>("editMode");
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(edit && tabs);
        QCOMPARE(edit->text(), QString("Edit mode"));
        QVERIFY(first->readOnly());
        QVERIFY(!edit->isChecked());
        QTest::mouseClick(edit, Qt::LeftButton);
        QVERIFY(!first->readOnly());
        first->select(2, 3);
        window.openPath(secondPath);
        auto *second = window.currentView();
        QVERIFY(second->readOnly());
        QVERIFY(!edit->isChecked());
        second->setCursor(7);
        QTest::keyClick(second, Qt::Key_Tab);
        QCOMPARE(window.currentView(), first);
        QVERIFY(edit->isChecked());
        QCOMPARE(first->selection().first, Offset(2));
        QCOMPARE(first->selection().second, Offset(3));
        QTest::keyClick(first, Qt::Key_Tab, Qt::ShiftModifier);
        QCOMPARE(window.currentView(), second);
        QCOMPARE(second->cursor(), Offset(7));
        QVERIFY(!edit->isChecked());
        tabs->tabBar()->setFocus();
        QTest::keyClick(tabs->tabBar(), Qt::Key_Tab);
        QCOMPARE(window.currentView(), first);
        QTest::keyClick(first, Qt::Key_F6);
        QVERIFY(first->textMode());
        auto *pattern = window.findChild<QLineEdit *>("searchPattern");
        pattern->setFocus();
        QTest::keyClick(pattern, Qt::Key_Tab);
        QCOMPARE(window.currentView(), first);
        QTest::mouseClick(edit, Qt::LeftButton);
        QVERIFY(first->readOnly());
        QVERIFY(!edit->isChecked());
        auto *toolbar = window.findChild<QToolBar *>("mainToolbar");
        auto *redo = toolbar->widgetForAction(window.findChild<QAction *>("actionRedo"));
        QVERIFY(redo && redo->geometry().right() < edit->geometry().left());
        QVERIFY(window.close());
    }
    void insertModeTracksTabsKeyboardAndByteEdits()
    {
        QTemporaryDir directory;
        const auto firstPath = directory.filePath("first.bin"), secondPath = directory.filePath("second.bin");
        for( const auto &path : {firstPath, secondPath} ) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("abcd"), qint64(4));
        }
        MainWindow window;
        window.openPath(firstPath);
        window.show();
        auto *first = window.currentView();
        auto *edit = window.findChild<QCheckBox *>("editMode");
        auto *insert = window.findChild<QCheckBox *>("insertMode");
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        auto *status = window.findChild<QLabel *>("documentStatus");
        QVERIFY(edit && insert && tabs && status);
        QVERIFY(!window.findChild<QAction *>("actionReadOnly"));
        QVERIFY(!window.findChild<QAction *>("actionInsertMode"));
        QCOMPARE(insert->text(), QString("Insert mode"));
        QVERIFY(edit->isVisible());
        QVERIFY(insert->isVisible());
        QVERIFY(edit->geometry().right() < insert->geometry().left());
        QVERIFY(!insert->isChecked());
        QVERIFY(!first->insertMode());
        QTest::mouseClick(insert, Qt::LeftButton);
        QVERIFY(first->insertMode());
        QVERIFY(first->readOnly());
        QTest::keyClicks(first, "FF");
        QVERIFY(!first->document()->dirty());
        QTest::mouseClick(edit, Qt::LeftButton);
        first->setCursor(1);
        QTest::keyClicks(first, "A5");
        QVERIFY(first->snapshot().read(0, 5) == Bytes({'a', 0xa5, 'b', 'c', 'd'}));
        first->undo();
        QVERIFY(!first->document()->dirty());
        first->setCursor(1);
        QTest::keyClick(first, Qt::Key_Insert);
        QVERIFY(!first->insertMode());
        QVERIFY(!insert->isChecked());
        QVERIFY(status->text().contains("OVR"));
        QTest::keyClicks(first, "FF");
        QCOMPARE(first->snapshot().size(), Offset(4));
        QVERIFY(first->snapshot().read(0, 4) == Bytes({'a', 0xff, 'c', 'd'}));
        first->undo();
        QVERIFY(!first->document()->dirty());
        QTest::keyClick(first, Qt::Key_Insert);
        QVERIFY(insert->isChecked());
        QVERIFY(status->text().contains("INS"));
        window.openPath(secondPath);
        auto *second = window.currentView();
        QVERIFY(second->readOnly());
        QVERIFY(!second->insertMode());
        QVERIFY(!insert->isChecked());
        QTest::mouseClick(edit, Qt::LeftButton);
        QTest::keyClick(second, Qt::Key_Insert);
        QVERIFY(insert->isChecked());
        QTest::mouseClick(insert, Qt::LeftButton);
        QVERIFY(!second->insertMode());
        tabs->setCurrentWidget(first);
        QVERIFY(insert->isChecked());
        first->setInsertMode(false);
        QVERIFY(!insert->isChecked());
        tabs->setCurrentWidget(second);
        first->setInsertMode(true);
        QVERIFY(!insert->isChecked());
        QVERIFY(!second->insertMode());
        tabs->setCurrentWidget(first);
        QVERIFY(insert->isChecked());
        QTest::mouseClick(edit, Qt::LeftButton);
        QVERIFY(first->readOnly());
        QVERIFY(insert->isChecked());
        QVERIFY(window.close());
    }
    void cancelSaveKeepsFileAndEdits()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("file.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("abcd");
        file.close();
        MainWindow window;
        window.openPath(path);
        window.show();
        auto *view = window.currentView();
        auto *edit = window.findChild<QCheckBox *>("editMode");
        QTest::mouseClick(edit, Qt::LeftButton);
        view->edit(0, 1, {0xff});
        QTest::mouseClick(edit, Qt::LeftButton);
        QVERIFY(view->readOnly());
        QVERIFY(view->document()->dirty());
        QVERIFY_EXCEPTION_THROWN(view->edit(0, 1, {0}), Error);
        view->undo();
        QCOMPARE(view->snapshot().read(0, 1).front(), std::uint8_t(0xff));
        QTest::mouseClick(edit, Qt::LeftButton);
        bool asked = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            asked = true;
            QVERIFY(dialog->text().contains(path));
            QCOMPARE(dialog->defaultButton(), dialog->button(QMessageBox::Cancel));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("abcd"));
            file.close();
            QTest::keyClick(dialog, Qt::Key_Return);
        });
        window.findChild<QAction *>("actionSave")->trigger();
        QVERIFY(asked);
        QVERIFY(!window.busy());
        QVERIFY(view->document()->dirty());
        QVERIFY(window.isWindowModified());
        QVERIFY(window.findChild<QAction *>("actionSave")->isEnabled());
        QCOMPARE(view->snapshot().read(0, 1).front(), std::uint8_t(0xff));
        confirmSave(window);
        window.findChild<QAction *>("actionSave")->trigger();
        auto *insert = window.findChild<QCheckBox *>("insertMode");
        QVERIFY(insert);
        QVERIFY(window.busy());
        QVERIFY(!insert->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QVERIFY(insert->isEnabled());
        QVERIFY(!view->document()->dirty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray::fromHex("ff626364"));
        file.close();
        window.findChild<QAction *>("actionSave")->trigger();
        QVERIFY(!window.busy());
        QVERIFY(!QApplication::activeModalWidget());
        QVERIFY(window.close());
    }
    void closeSavesWithOneConfirmation()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("close.bin");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("ab");
        file.close();
        MainWindow window;
        window.openPath(path);
        window.show();
        window.currentView()->setReadOnly(false);
        window.currentView()->edit(0, 1, {0xff});
        int confirmations = 0;
        QTimer responder;
        connect(&responder, &QTimer::timeout, &window, [&] {
            if( auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()) ) {
                ++confirmations;
                QTest::mouseClick(dialog->button(QMessageBox::Save), Qt::LeftButton);
            }
        });
        responder.start(10);
        QVERIFY(!window.close());
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QCOMPARE(confirmations, 1);
        QVERIFY(!window.isVisible());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray::fromHex("ff62"));
    }
    void saveAsConfirmsOverwriteAndAllowsReadOnlyCopy()
    {
        QTemporaryDir directory;
        const auto original = directory.filePath("original.bin"), copy = directory.filePath("copy.bin");
        for( const auto &path : {original, copy} ) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("ab");
        }
        MainWindow window;
        window.openPath(original);
        window.show();
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->edit(0, 1, {0xff});
        view->setReadOnly(true);
        bool acceptOverwrite = false;
        int confirmations = 0;
        QTimer responder;
        connect(&responder, &QTimer::timeout, &window, [&] {
            if( auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()) ) {
                auto *name = dialog->findChild<QLineEdit *>("fileNameEdit");
                QVERIFY(name);
                name->setText(copy);
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
            } else if( auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()) ) {
                ++confirmations;
                if( !dialog->text().contains(copy) ) {
                    qWarning("Unexpected save dialog: %s", qPrintable(dialog->text()));
                    responder.stop();
                    dialog->reject();
                }
                QVERIFY(dialog->text().contains(copy));
                QTest::mouseClick(dialog->button(acceptOverwrite ? QMessageBox::Save : QMessageBox::Cancel),
                                  Qt::LeftButton);
            }
        });
        responder.start(10);
        window.findChild<QAction *>("actionSaveAs")->trigger();
        QCOMPARE(confirmations, 1);
        QVERIFY(view->document()->dirty());
        QVERIFY(window.isWindowModified());
        QFile copyFile(copy);
        QVERIFY(copyFile.open(QIODevice::ReadOnly));
        QCOMPARE(copyFile.readAll(), QByteArray("ab"));
        copyFile.close();
        acceptOverwrite = true;
        window.findChild<QAction *>("actionSaveAs")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(), 10000);
        QCOMPARE(confirmations, 2);
        QVERIFY(view->readOnly());
        QVERIFY(!view->document()->dirty());
        QVERIFY(!window.isWindowModified());
        QVERIFY(window.windowTitle().contains("copy.bin[*]"));
        QVERIFY(copyFile.open(QIODevice::ReadOnly));
        QCOMPARE(copyFile.readAll(), QByteArray::fromHex("ff62"));
        QFile originalFile(original);
        QVERIFY(originalFile.open(QIODevice::ReadOnly));
        QCOMPARE(originalFile.readAll(), QByteArray("ab"));
        QVERIFY(window.close());
    }
    void cancelClosePreservesDocument()
    {
        MainWindow window;
        window.show();
        auto *view = window.currentView();
        view->setReadOnly(false);
        view->edit(0, 0, {0x41});
        QTimer::singleShot(0, [] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QTest::mouseClick(dialog->button(QMessageBox::Cancel), Qt::LeftButton);
        });
        QVERIFY(!window.close());
        QCOMPARE(window.currentView(), view);
        QVERIFY(view->snapshot().read(0, 1) == Bytes({0x41}));
        view->undo();
        QVERIFY(window.close());
    }
};

QTEST_MAIN(GuiTests)
#include "test_gui.moc"
