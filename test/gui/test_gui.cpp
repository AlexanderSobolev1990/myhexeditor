//----------------------------------------------------------------------------------------------------------------------
/// \file test_gui.cpp
/// \brief Проверки ввода, 64-битной навигации и фонового сохранения настоящего GUI

#include "gui/main_window.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QLineEdit>
#include <QMessageBox>
#include <QSettings>
#include <QSignalSpy>
#include <QTabWidget>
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
