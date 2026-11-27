//----------------------------------------------------------------------------------------------------------------------
/// \file test_gui.cpp
/// \brief Проверки ввода, 64-битной навигации и фонового сохранения настоящего GUI

#include "gui/main_window.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDockWidget>
#include <QFile>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSettings>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <fcntl.h>
#include <unistd.h>

using namespace MyHexEditor;
using namespace MyHexEditor::Gui;

class GuiTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName("myHexEditor-tests");
        QCoreApplication::setApplicationName("myHexEditor-tests");
        QSettings().clear();
    }
    void init()
    {
        QSettings().clear();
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
        view.show();
        view.setFocus();
        view.setEncoding("Windows-1251");
        QTest::keyClick(&view, Qt::Key_Tab);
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
        view->edit(0, 1, {0xff});
        auto *save = window.findChild<QAction *>("actionSave");
        QVERIFY(save);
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
        view->annotations = {{2, 8, "range", "#abc123"}};
        view->edit(4, 2, {});
        QCOMPARE(view->annotations.at(0).begin, Offset(2));
        QCOMPARE(view->annotations.at(0).end, Offset(6));
        view->undo();
        QCOMPARE(view->annotations.at(0).end, Offset(8));
        view->redo();
        QCOMPARE(view->annotations.at(0).end, Offset(6));
        auto *save = window.findChild<QAction *>("actionSave");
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
    void cancelClosePreservesDocument()
    {
        MainWindow window;
        window.show();
        auto *view = window.currentView();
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
