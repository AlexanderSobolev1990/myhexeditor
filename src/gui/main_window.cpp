//----------------------------------------------------------------------------------------------------------------------
/// \file main_window.cpp
/// \brief Управление документами; тяжёлые операции выполняются вне GUI-потока

#include "main_window.hpp"
#include "data_interpreter.hpp"

#include <QAbstractTableModel>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <unistd.h>

namespace myhexeditor
{
namespace Gui
{
namespace
{
std::string pathBytes(const QString &path)
{
    return QFile::encodeName(path).toStdString();
}
QString offsetText(Offset value)
{
    return QString("0x%1").arg(value, 0, 16).toUpper();
}
constexpr std::size_t ResultLimit = 100000;
constexpr int LayoutVersion = 1;
void validateAnnotations(const std::vector<Annotation> &tags)
{
    std::size_t bytes = tags.size() * sizeof(Annotation);
    for( const auto &tag : tags ) {
        bytes += tag.text.size() + tag.color.size();
    }
    if( tags.size() > ResultLimit || bytes > 8 * 1024 * 1024 ) {
        throw Error("GUI annotations exceed the 8 MiB / 100000 entry limit");
    }
}
} // namespace

class ResultModel final : public QAbstractTableModel
{
public:
    std::vector<Result> rows;
    explicit ResultModel(QObject *parent) : QAbstractTableModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(rows.size());
    }
    int columnCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : 3;
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if( !index.isValid() || index.row() < 0 || static_cast<std::size_t>(index.row()) >= rows.size() ) {
            return {};
        }
        const auto &row = rows[static_cast<std::size_t>(index.row())];
        if( role == Qt::DisplayRole ) {
            if( index.column() == 0 ) {
                return offsetText(row.offset);
            }
            if( index.column() == 1 ) {
                return QString::number(row.length);
            }
            return row.text;
        }
        return {};
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if( orientation == Qt::Horizontal && role == Qt::DisplayRole ) {
            return section == 0 ? "Offset" : section == 1 ? "Length" : "Description";
        }
        return QAbstractTableModel::headerData(section, orientation, role);
    }
    void replace(std::vector<Result> values)
    {
        beginResetModel();
        rows = std::move(values);
        endResetModel();
    }
};

QString MainWindow::text(const char *ru, const char *en) const
{
    return QString::fromUtf8(russian_ ? ru : en);
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setObjectName("mainWindow");
    QSettings settings;
    russian_ =
        settings.value("language", QLocale::system().language() == QLocale::Russian ? "ru" : "en").toString() == "ru";
    resize(1200, 800);
    setAcceptDrops(true);
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName("documentTabs");
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    tabs_->tabBar()->installEventFilter(this);
    setCentralWidget(tabs_);
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { refresh(); });
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) { safe([&] { closeTab(index); }); });
    buildPanels();
    buildMenus();
    status_ = new QLabel(this);
    status_->setObjectName("documentStatus");
    statusBar()->addWidget(status_, 1);
    modificationStatus_ = new QLabel(this);
    modificationStatus_->setObjectName("modificationStatus");
    modificationStatus_->setToolTip(text("Состояние данных относительно открытия или последнего сохранения",
                                         "Data state relative to opening or the last successful save"));
    statusBar()->addPermanentWidget(modificationStatus_);
    annotationStatus_ = new QLabel(this);
    annotationStatus_->setObjectName("annotationStatus");
    annotationStatus_->setText(text("TAG: изменена", "TAG: modified"));
    annotationStatus_->setToolTip(
        text("Сохраните разметку командой «Экспорт TAG»", "Save annotations with Export TAG"));
    annotationStatus_->hide();
    statusBar()->addPermanentWidget(annotationStatus_);
    progress_ = new QProgressBar(this);
    progress_->setMaximumWidth(180);
    progress_->hide();
    statusBar()->addPermanentWidget(progress_);
    cancel_ = new QPushButton(text("Отмена", "Cancel"), this);
    cancel_->hide();
    statusBar()->addPermanentWidget(cancel_);
    connect(cancel_, &QPushButton::clicked, this, [this] { cancelled_.store(true); });
    jobTimer_ = new QTimer(this);
    jobTimer_->setInterval(50);
    connect(jobTimer_, &QTimer::timeout, this, &MainWindow::pollJob);
    checkpointTimer_ = new QTimer(this);
    checkpointTimer_->setInterval(1000);
    checkpointTimer_->setSingleShot(true);
    connect(checkpointTimer_, &QTimer::timeout, this, [this] {
        for( int i = 0; i < tabs_->count(); ++i ) {
            try {
                auto *view = static_cast<HexView *>(tabs_->widget(i));
                checkpointView(view);
            } catch( const std::exception &error ) {
                statusBar()->showMessage(text("Ошибка восстановления: ", "Recovery checkpoint failed: ") +
                                             QString::fromUtf8(error.what()),
                                         15000);
            }
        }
    });
    if( settings.contains("geometry") ) {
        restoreGeometry(settings.value("geometry").toByteArray());
    }
    if( settings.contains("layout") ) {
        const auto savedLayout = settings.value("layout").toByteArray();
        if( !restoreState(savedLayout, LayoutVersion) ) {
            // Сохранить остальные панели старой раскладки, переместив только две изменённые.
            restoreState(savedLayout);
            placeAnalysisPanels();
        }
    }
    // Старые раскладки могли сохранять панель снизу или в отдельном окне.
    removeToolBar(toolbar_);
    addToolBar(Qt::TopToolBarArea, toolbar_);
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->setAllowedAreas(Qt::TopToolBarArea);
    toolbar_->show();
    addDocument(std::make_shared<Document>());
}

MainWindow::~MainWindow()
{
    cancelled_.store(true);
    if( future_.valid() ) {
        future_.wait();
    }
}

HexView *MainWindow::currentView() const
{
    return static_cast<HexView *>(tabs_->currentWidget());
}
bool MainWindow::busy() const
{
    return busy_;
}

void MainWindow::switchTab(int direction)
{
    if( !busy_ && tabs_->count() ) {
        tabs_->setCurrentIndex((tabs_->currentIndex() + direction + tabs_->count()) % tabs_->count());
        currentView()->setFocus();
    }
}

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
    if( object == tabs_->tabBar() && event->type() == QEvent::KeyPress ) {
        auto *key = static_cast<QKeyEvent *>(event);
        if( (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) &&
            !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) ) {
            switchTab(key->key() == Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier) ? -1 : 1);
            return true;
        }
    }
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::safe(const std::function<void()> &operation)
{
    try {
        operation();
    } catch( const Cancelled & ) {
        statusBar()->showMessage(text("Операция отменена", "Operation cancelled"), 5000);
    } catch( const std::exception &error ) {
        QMessageBox::critical(this, "myhexeditor", QString::fromUtf8(error.what()));
    }
}

QAction *MainWindow::action(const QString &caption, const QString &name, const QKeySequence &shortcut,
                            const std::function<void()> &callback)
{
    auto *item = new QAction(caption, this);
    item->setObjectName(name);
    item->setShortcut(shortcut);
    connect(item, &QAction::triggered, this, [this, callback] {
        if( !busy_ ) {
            safe(callback);
        }
    });
    actions_.push_back(item);
    return item;
}

void MainWindow::buildMenus()
{
    // Некоторые темы Fly рисуют тёмную полосу, оставляя чёрный текст из светлой палитры.
    menuBar()->setStyleSheet(
        "QMenuBar { background: palette(window); color: palette(window-text); }"
        "QMenuBar::item { background: transparent; }"
        "QMenuBar::item:selected { background: palette(highlight); color: palette(highlighted-text); }");
    auto *file = menuBar()->addMenu(text("&Файл", "&File"));
    auto *toolbar = toolbar_ = addToolBar(text("Основное", "Main"));
    toolbar->setObjectName("mainToolbar");
    toolbar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setAllowedAreas(Qt::TopToolBarArea);
    auto add = [&](QMenu *menu, const char *ru, const char *en, const char *name, const QKeySequence &shortcut,
                   const std::function<void()> &callback, bool tool = false) {
        auto *item = action(text(ru, en), name, shortcut, callback);
        menu->addAction(item);
        if( tool ) {
            toolbar->addAction(item);
        }
        return item;
    };
    add(file, "Создать", "New", "actionNew", QKeySequence::New, [this] { addDocument(std::make_shared<Document>()); });
    add(file, "Открыть…", "Open…", "actionOpen", QKeySequence::Open, [this] {
        const auto paths = QFileDialog::getOpenFileNames(this, text("Открыть файлы", "Open files"));
        for( const auto &path : paths ) {
            openPath(path);
        }
    });
    auto *recent = file->addMenu(text("Последние файлы", "Recent files"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent] {
        recent->clear();
        const auto paths = QSettings().value("recent").toStringList();
        for( const auto &path : paths ) {
            auto *item = recent->addAction(path);
            connect(item, &QAction::triggered, this, [this, path] {
                if( !busy_ ) {
                    safe([&] { openPath(path); });
                }
            });
        }
    });
    file->addSeparator();
    saveAction_ = add(
        file, "Сохранить", "Save", "actionSave", QKeySequence::Save, [this] { saveView(currentView(), false); }, true);
    saveAsAction_ = add(file, "Сохранить как…", "Save As…", "actionSaveAs", QKeySequence::SaveAs,
                        [this] { saveView(currentView(), true); });
    add(file, "Экспорт диапазона…", "Export range…", "actionExport", QKeySequence("Ctrl+Alt+S"),
        [this] { exportSelection(); });
    add(file, "Закрыть вкладку", "Close tab", "actionClose", QKeySequence::Close,
        [this] { closeTab(tabs_->currentIndex()); });
    file->addSeparator();
    add(file, "Выход", "Quit", "actionQuit", QKeySequence::Quit, [this] { close(); });

    auto *edit = menuBar()->addMenu(text("&Правка", "&Edit"));
    toolbar->addSeparator();
    undoAction_ = add(
        edit, "Отменить", "Undo", "actionUndo", QKeySequence::Undo,
        [this] {
            if( currentView() ) {
                currentView()->undo();
            }
        },
        true);
    redoAction_ = add(
        edit, "Повторить", "Redo", "actionRedo", QKeySequence::Redo,
        [this] {
            if( currentView() ) {
                currentView()->redo();
            }
        },
        true);
    edit->addSeparator();
    add(edit, "Вырезать", "Cut", "actionCut", QKeySequence::Cut, [this] { copy(true); });
    add(edit, "Копировать HEX", "Copy HEX", "actionCopy", QKeySequence::Copy, [this] { copy(); });
    add(edit, "Копировать дамп", "Copy dump", "actionCopyDump", QKeySequence("Ctrl+Shift+C"),
        [this] { copy(false, true); });
    add(edit, "Вставить", "Paste", "actionPaste", QKeySequence::Paste, [this] { paste(); });
    add(edit, "Выделить всё", "Select all", "actionSelectAll", QKeySequence::SelectAll, [this] {
        if( currentView() ) {
            currentView()->select(0, currentView()->snapshot().size());
        }
    });
    add(edit, "Выделить диапазон…", "Select range…", "actionSelectRange", QKeySequence("Ctrl+L"),
        [this] { selectRange(); });
    add(edit, "Вставить байты…", "Insert bytes…", "actionInsertBytes", {}, [this] { insertBytes(); });
    add(edit, "Заполнить диапазон…", "Fill range…", "actionFill", {}, [this] { fill(); });

    auto *search = menuBar()->addMenu(text("&Поиск", "&Search"));
    add(search, "Найти…", "Find…", "actionFind", QKeySequence::Find, [this] {
        auto *dock = findChild<QDockWidget *>("searchDock");
        dock->show();
        dock->raise();
        pattern_->setFocus();
        pattern_->selectAll();
    });
    add(search, "Следующее совпадение", "Find next", "actionFindNext", QKeySequence::FindNext,
        [this] { runSearch(false); });
    add(search, "Предыдущее совпадение", "Find previous", "actionFindPrevious", QKeySequence::FindPrevious,
        [this] { runSearch(false, true); });
    add(search, "Найти все", "Find all", "actionFindAll", {}, [this] { runSearch(true); });
    add(search, "Заменить все…", "Replace all…", "actionReplaceAll", QKeySequence::Replace, [this] { replaceAll(); });
    add(search, "Перейти к адресу…", "Go to offset…", "actionGoto", QKeySequence("Ctrl+G"), [this] {
        auto *view = currentView();
        if( !view ) {
            return;
        }
        bool accepted = false;
        const auto value = QInputDialog::getText(this, text("Переход", "Go to offset"),
                                                 text("Адрес: DEC или 0xHEX", "Address: DEC or 0xHEX"),
                                                 QLineEdit::Normal, offsetText(view->cursor()), &accepted);
        if( accepted ) {
            const auto offset = parseOffset(value.toStdString());
            checkRange(offset, 0, view->snapshot().size());
            view->setCursor(offset);
        }
    });

    toolbar->addSeparator();
    editMode_ = new QCheckBox("Edit mode", toolbar);
    editMode_->setObjectName("editMode");
    editMode_->setToolTip(text("Разрешить изменение текущего документа", "Allow editing the current document"));
    toolbar->addWidget(editMode_);
    connect(editMode_, &QCheckBox::toggled, this, [this](bool checked) {
        if( currentView() && !busy_ ) {
            currentView()->setReadOnly(!checked);
        }
    });
    insertMode_ = new QCheckBox("Insert mode", toolbar);
    insertMode_->setObjectName("insertMode");
    insertMode_->setToolTip(
        text("Включено — вставка, выключено — перезапись. Клавиша Insert переключает режим при правке.",
             "Checked: insert; unchecked: overwrite. The Insert key toggles the mode while editing."));
    toolbar->addWidget(insertMode_);
    connect(insertMode_, &QCheckBox::toggled, this, [this](bool checked) {
        if( currentView() && !busy_ ) {
            currentView()->setInsertMode(checked);
        }
    });

    auto *view = menuBar()->addMenu(text("&Вид", "&View"));
    auto *columns = view->addMenu(text("Байтов в строке", "Bytes per row"));
    for( int count : {8, 16, 32} ) {
        auto *item = columns->addAction(QString::number(count));
        connect(item, &QAction::triggered, this, [this, count] {
            if( currentView() ) {
                currentView()->setColumns(count);
            }
            QSettings().setValue("columns", count);
        });
    }
    auto *decimal = view->addAction(text("Десятичные адреса", "Decimal addresses"));
    decimal->setCheckable(true);
    connect(decimal, &QAction::toggled, this, [this](bool value) {
        for( int i = 0; i < tabs_->count(); ++i ) {
            static_cast<HexView *>(tabs_->widget(i))->setDecimalAddresses(value);
        }
    });
    view->addSeparator();
    for( auto *dock : findChildren<QDockWidget *>() ) {
        view->addAction(dock->toggleViewAction());
    }
    add(view, "Шрифт…", "Font…", "actionFont", {}, [this] {
        if( !currentView() ) {
            return;
        }
        bool accepted = false;
        const auto font =
            QFontDialog::getFont(&accepted, currentView()->font(), this, text("Моноширинный шрифт", "Monospaced font"),
                                 QFontDialog::MonospacedFonts);
        if( accepted ) {
            for( int i = 0; i < tabs_->count(); ++i ) {
                tabs_->widget(i)->setFont(font);
            }
            QSettings().setValue("font", font);
        }
    });

    auto *tools = menuBar()->addMenu(text("&Инструменты", "&Tools"));
    add(tools, "Сравнить файлы…", "Compare files…", "actionCompare", {}, [this] { compareFiles(); });
    add(tools, "Контрольная сумма…", "Checksum…", "actionChecksum", {}, [this] { calculateChecksum(); });
    add(tools, "Экспорт XOR…", "Export XOR…", "actionXor", {}, [this] {
        auto *view = currentView();
        if( !view ) {
            return;
        }
        bool accepted = false;
        const auto key =
            QInputDialog::getText(this, "XOR", text("Ключ HEX", "HEX key"), QLineEdit::Normal, {}, &accepted);
        if( !accepted ) {
            return;
        }
        const auto state = xorView(view->snapshot(), parseHex(key.toStdString()));
        const auto path = QFileDialog::getSaveFileName(this, text("Экспорт XOR", "Export XOR"));
        if( path.isEmpty() ) {
            return;
        }
        checkOutputPath(path);
        startJob(
            "XOR",
            [state, path](const Task &task) {
                atomicExport(state, pathBytes(path), 0, state.size(), task);
                return JobResult{};
            },
            [this](JobResult) { statusBar()->showMessage(text("Экспорт завершён", "Export complete"), 5000); });
    });
    tools->addSeparator();
    add(tools, "Добавить закладку…", "Add annotation…", "actionAnnotation", QKeySequence("Ctrl+B"),
        [this] { addAnnotation(); });
    add(tools, "Импорт TAG…", "Import TAG…", "actionImportTags", {}, [this] { importAnnotations(false); });
    add(tools, "Применить шаблон…", "Apply template…", "actionImportTemplate", {}, [this] { importAnnotations(true); });
    add(tools, "Экспорт TAG…", "Export TAG…", "actionExportTags", {}, [this] { exportAnnotations(); });

    auto *settings = menuBar()->addMenu(text("Настройки", "Settings"));
    auto *language = settings->addMenu("Язык / Language");
    for( const auto &locale : {QString("ru"), QString("en")} ) {
        auto *item = language->addAction(locale == "ru" ? "Русский" : "English");
        connect(item, &QAction::triggered, this, [this, locale] {
            QSettings().setValue("language", locale);
            QMessageBox::information(this, "myhexeditor",
                                     text("Язык изменится после перезапуска.", "Language will change after restart."));
        });
    }
    auto *help = menuBar()->addMenu(text("Справка", "Help"));
    add(help, "О программе", "About", "actionAbout", {}, [this] {
        QMessageBox::about(this, "myhexeditor",
                           text("Двоичный редактор\n", "Binary editor\n") +
                               "myhexeditor " MYHEXEDITOR_VERSION
                               "\nC++14 · Qt 5 · CLI/TUI without Qt\nGPL-3.0-or-later");
    });
}

void MainWindow::buildPanels()
{
    auto *searchDock = new QDockWidget(text("Поиск и замена", "Search and replace"), this);
    searchDock->setObjectName("searchDock");
    auto *searchWidget = new QWidget(searchDock);
    auto *form = new QFormLayout(searchWidget);
    pattern_ = new QLineEdit(searchWidget);
    pattern_->setObjectName("searchPattern");
    pattern_->setMaxLength(65536);
    replacement_ = new QLineEdit(searchWidget);
    replacement_->setObjectName("replacementPattern");
    replacement_->setMaxLength(65536);
    searchType_ = new QComboBox(searchWidget);
    searchType_->addItems({"HEX / ??", text("Текст UTF-8", "UTF-8 text")});
    ignoreCase_ = new QCheckBox(text("Без учёта регистра ASCII", "Ignore ASCII case"), searchWidget);
    form->addRow(text("Формат", "Format"), searchType_);
    form->addRow(text("Найти", "Find"), pattern_);
    form->addRow(ignoreCase_);
    form->addRow(text("Заменить (HEX)", "Replace (HEX)"), replacement_);
    auto *buttons = new QWidget(searchWidget);
    auto *row = new QHBoxLayout(buttons);
    row->setContentsMargins(0, 0, 0, 0);
    for( int mode = 0; mode < 3; ++mode ) {
        auto *button = new QPushButton(mode == 0   ? text("Далее", "Next")
                                       : mode == 1 ? text("Все", "All")
                                                   : text("Заменить все", "Replace all"),
                                       buttons);
        row->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, mode] {
            if( !busy_ ) {
                safe([&] {
                    if( mode == 2 ) {
                        replaceAll();
                    } else {
                        runSearch(mode == 1);
                    }
                });
            }
        });
    }
    form->addRow(buttons);
    searchDock->setWidget(searchWidget);
    addDockWidget(Qt::LeftDockWidgetArea, searchDock);
    connect(pattern_, &QLineEdit::returnPressed, this, [this] {
        if( !busy_ ) {
            safe([&] { runSearch(false); });
        }
    });

    auto *detailDock = new QDockWidget(text("Интерпретатор и дизассемблер", "Interpreter and disassembler"), this);
    detailDock->setObjectName("detailsDock");
    auto *detailWidget = new QWidget(detailDock);
    auto *layout = new QVBoxLayout(detailWidget);
    encoding_ = new QComboBox(detailWidget);
    encoding_->setObjectName("documentEncoding");
    encoding_->addItems({"ISO-8859-1", "Windows-1251", "KOI8-R", "UTF-8", "UTF-16LE", "UTF-16BE"});
    layout->addWidget(encoding_);
    auto *detailTabs = new QTabWidget(detailWidget);
    detailTabs->setObjectName("analysisTabs");
    interpreter_ = new DataInterpreter(russian_, detailTabs);
    detailTabs->addTab(interpreter_, text("Интерпретатор", "Interpreter"));
    disassembly_ = new QPlainTextEdit(detailTabs);
    disassembly_->setObjectName("disassembler");
    disassembly_->setReadOnly(true);
    disassembly_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    disassembly_->setLineWrapMode(QPlainTextEdit::NoWrap);
    detailTabs->addTab(disassembly_, text("Дизассемблер", "Disassembler"));
    layout->addWidget(detailTabs, 1);
    detailDock->setWidget(detailWidget);
    addDockWidget(Qt::LeftDockWidgetArea, detailDock);
    connect(encoding_, &QComboBox::currentTextChanged, this, [this](const QString &value) {
        if( currentView() ) {
            currentView()->setEncoding(value.toLatin1());
        }
        QSettings().setValue("encoding", value);
    });
    encoding_->setCurrentText(QSettings().value("encoding", "ISO-8859-1").toString());

    auto *comparisonDock = new QDockWidget(text("Сравнение", "Comparison"), this);
    comparisonDock->setObjectName("comparisonDock");
    addDockWidget(Qt::BottomDockWidgetArea, comparisonDock);
    comparisonDock->hide();

    auto *resultDock = new QDockWidget(text("Результаты и закладки", "Results and annotations"), this);
    resultDock->setObjectName("resultsDock");
    results_ = new QTableView(resultDock);
    results_->setObjectName("resultsTable");
    resultModel_ = new ResultModel(results_);
    results_->setModel(resultModel_);
    results_->setSelectionBehavior(QAbstractItemView::SelectRows);
    results_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results_->horizontalHeader()->setStretchLastSection(true);
    resultDock->setWidget(results_);
    addDockWidget(Qt::BottomDockWidgetArea, resultDock);
    connect(results_, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
        safe([&] {
            if( busy_ || !resultView_ || tabs_->indexOf(resultView_) < 0 ||
                resultView_->revision() != resultRevision_ ) {
                return;
            }
            const auto &result = resultModel_->rows.at(static_cast<std::size_t>(index.row()));
            tabs_->setCurrentWidget(resultView_);
            resultView_->select(std::min(result.offset, resultView_->snapshot().size()),
                                std::min(result.length, resultView_->snapshot().size() -
                                                            std::min(result.offset, resultView_->snapshot().size())));
            resultView_->setFocus();
        });
    });
    placeAnalysisPanels();
}

void MainWindow::placeAnalysisPanels()
{
    auto *search = findChild<QDockWidget *>("searchDock");
    auto *details = findChild<QDockWidget *>("detailsDock");
    search->setFloating(false);
    details->setFloating(false);
    addDockWidget(Qt::LeftDockWidgetArea, search);
    addDockWidget(Qt::LeftDockWidgetArea, details);
    splitDockWidget(search, details, Qt::Vertical);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    resizeDocks({search, details}, {220, 440}, Qt::Vertical);
    resizeDocks({search}, {320}, Qt::Horizontal);
}

void MainWindow::addDocument(std::shared_ptr<Document> document)
{
    auto *view = new HexView(std::move(document), tabs_);
    QSettings settings;
    view->setColumns(settings.value("columns", 16).toInt());
    if( settings.contains("font") ) {
        view->setFont(settings.value("font").value<QFont>());
    }
    view->setEncoding(settings.value("encoding", "ISO-8859-1").toByteArray());
    tabs_->addTab(view, text("Без имени", "Untitled"));
    tabs_->setCurrentWidget(view);
    connect(view, &HexView::changed, this, [this, view] {
        if( resultView_ == view && resultRevision_ != view->revision() ) {
            resultModel_->replace({});
            resultView_ = nullptr;
        }
        refresh();
        checkpointTimer_->start();
    });
    connect(view, &HexView::cursorMoved, this, [this] { updateDetails(); });
    connect(view, &HexView::readOnlyChanged, this, [this] { refresh(); });
    connect(view, &HexView::insertModeChanged, this, [this] { refresh(); });
    connect(view, &HexView::encodingChanged, this, [this] { refresh(); });
    connect(view, &HexView::annotationsChanged, this, [this] {
        refresh();
        checkpointTimer_->start();
    });
    connect(view, &HexView::tabRequested, this, &MainWindow::switchTab);
    connect(view, &HexView::problem, this,
            [this](const QString &message) { QMessageBox::warning(this, "myhexeditor", message); });
    connect(view, &HexView::copyRequested, this, [this] { safe([&] { copy(); }); });
    connect(view, &HexView::pasteRequested, this, [this] {
        if( !busy_ ) {
            safe([&] { paste(); });
        }
    });
    refresh();
    view->setFocus();
}

void MainWindow::openPath(const QString &path)
{
    if( busy_ ) {
        return;
    }
    const auto absolute = QFileInfo(path).absoluteFilePath();
    for( int i = 0; i < tabs_->count(); ++i ) {
        auto *view = static_cast<HexView *>(tabs_->widget(i));
        if( QFileInfo(QString::fromStdString(view->document()->path())).canonicalFilePath() ==
                QFileInfo(absolute).canonicalFilePath() &&
            !view->document()->path().empty() ) {
            tabs_->setCurrentIndex(i);
            return;
        }
    }
    auto document = std::make_shared<Document>(pathBytes(absolute));
    auto *empty = currentView();
    const bool removeEmpty =
        empty && empty->document()->path().empty() && !empty->document()->dirty() && !empty->annotationsDirty();
    addDocument(document);
    const auto tagsPath = absolute + ".tags";
    if( QFileInfo::exists(tagsPath) ) {
        try {
            auto tags = importTags(pathBytes(tagsPath), document->size());
            validateAnnotations(tags);
            currentView()->annotations = std::move(tags);
            currentView()->markAnnotationsModified(false);
        } catch( const std::exception &error ) {
            statusBar()->showMessage(QString::fromUtf8(error.what()), 10000);
        }
    }
    if( removeEmpty ) {
        deleteTab(empty);
    }
    QSettings settings;
    auto recent = settings.value("recent").toStringList();
    recent.removeAll(absolute);
    recent.prepend(absolute);
    while( recent.size() > 10 ) {
        recent.removeLast();
    }
    settings.setValue("recent", recent);
    refresh();
}

void MainWindow::openRecovered(std::unique_ptr<Document> document)
{
    const auto tags = document->sessionPath() + "/annotations.tags";
    addDocument(std::shared_ptr<Document>(std::move(document)));
    if( QFileInfo::exists(QString::fromStdString(tags)) ) {
        try {
            auto annotations = importTags(tags, currentView()->snapshot().size());
            validateAnnotations(annotations);
            currentView()->annotations = std::move(annotations);
            currentView()->markAnnotationsRecovered();
        } catch( const std::exception &error ) {
            QMessageBox::warning(this, "myhexeditor", QString::fromUtf8(error.what()));
        }
    }
}

void MainWindow::refresh()
{
    for( int i = 0; i < tabs_->count(); ++i ) {
        auto *view = static_cast<HexView *>(tabs_->widget(i));
        const auto path = QString::fromStdString(view->document()->path());
        tabs_->setTabText(i, (path.isEmpty() ? text("Без имени", "Untitled") : QFileInfo(path).fileName()) +
                                 (view->document()->dirty() ? " *" : "") + (view->annotationsDirty() ? " [TAG*]" : ""));
        tabs_->setTabToolTip(i, path + (view->annotationsDirty()
                                            ? "\n" + text("Разметка TAG не сохранена", "TAG annotations are not saved")
                                            : QString()));
    }
    auto *view = currentView();
    const bool modified = view && view->document()->dirty();
    const auto path = view ? QString::fromStdString(view->document()->path()) : QString();
    const auto name = path.isEmpty() ? text("Без имени", "Untitled") : QFileInfo(path).fileName();
    setWindowTitle(view ? name + "[*]" + (view->annotationsDirty() ? " [TAG*]" : "") + " — myhexeditor"
                        : QString("myhexeditor"));
    setWindowModified(modified);
    if( modificationStatus_ ) {
        modificationStatus_->setText(!view            ? QString()
                                     : modified       ? text("Данные изменены", "Data modified")
                                     : path.isEmpty() ? text("Новый файл", "New file")
                                                      : text("Без изменений", "Unmodified"));
        annotationStatus_->setVisible(view && view->annotationsDirty());
    }
    if( encoding_ && view ) {
        const QSignalBlocker block(encoding_);
        encoding_->setCurrentText(QString::fromLatin1(view->encoding()));
    }
    if( editMode_ ) {
        const QSignalBlocker block(editMode_);
        editMode_->setChecked(view && !view->readOnly());
        const auto style = editMode_->isChecked() ? QString("QCheckBox { color: #d02020; }") : QString();
        if( editMode_->styleSheet() != style ) {
            editMode_->setStyleSheet(style);
        }
        editMode_->setEnabled(view && !busy_);
    }
    if( insertMode_ ) {
        const QSignalBlocker block(insertMode_);
        insertMode_->setChecked(view && view->insertMode());
        insertMode_->setEnabled(view && !busy_);
    }
    updateActionState();
    updateDetails();
}

void MainWindow::updateActionState()
{
    for( auto *item : actions_ ) {
        item->setEnabled(!busy_);
    }
    const auto *view = currentView();
    const bool available = view && !busy_;
    const bool editable = available && !view->readOnly();
    saveAction_->setEnabled(editable && (view->document()->dirty() || view->document()->path().empty()));
    saveAsAction_->setEnabled(available);
    undoAction_->setEnabled(editable && view->document()->canUndo());
    redoAction_->setEnabled(editable && view->document()->canRedo());
}

void MainWindow::updateDetails()
{
    auto *view = currentView();
    if( !view || !interpreter_ ) {
        return;
    }
    const auto state = view->snapshot();
    const auto cursor = view->cursor();
    const auto selected = view->selection();
    if( status_ ) {
        status_->setText(text("Адрес ", "Offset ") + offsetText(cursor) + "  |  " + QString::number(cursor) + "  |  " +
                         text("Размер ", "Size ") + QString::number(state.size()) + "  |  " +
                         text("Выделено ", "Selected ") + QString::number(selected.second) + "  |  " +
                         (view->readOnly() ? "RO" : "RW") + "  " + (view->insertMode() ? "INS" : "OVR") + "  " +
                         (view->textMode() ? "TEXT" : "HEX"));
    }
    try {
        const auto bytes = state.read(cursor, static_cast<std::size_t>(std::min<Offset>(64, state.size() - cursor)));
        if( selected.second ) {
            interpreter_->setData(
                state.read(selected.first, static_cast<std::size_t>(std::min<Offset>(8, selected.second))));
        } else {
            interpreter_->setData(bytes);
        }
        disassembly_->setPlainText("x86-64\n" + QString::fromStdString(disassemble(bytes, cursor, 64)));
    } catch( const std::exception &error ) {
        const auto message = QString::fromUtf8(error.what());
        interpreter_->setError(message);
        disassembly_->setPlainText(message);
    }
}

void MainWindow::saveView(HexView *view, bool saveAs, std::function<void()> after, bool confirmed)
{
    if( !view || busy_ ) {
        return;
    }
    if( !saveAs && !view->document()->path().empty() && !view->document()->dirty() ) {
        if( after ) {
            after();
        }
        return;
    }
    if( view->readOnly() && !saveAs ) {
        throw Error("Document is read-only; use Save As");
    }
    QString path = QString::fromStdString(view->document()->path());
    const bool choosePath = saveAs || path.isEmpty();
    if( choosePath ) {
        path = QFileDialog::getSaveFileName(this, text("Сохранить как", "Save As"), path, {}, nullptr,
                                            QFileDialog::DontConfirmOverwrite);
        if( path.isEmpty() ) {
            closing_ = false;
            return;
        }
    }
    path = QFileInfo(path).absoluteFilePath();
    checkOutputPath(path, view->readOnly() ? nullptr : view);
    if( (choosePath && QFileInfo::exists(path)) || (!choosePath && !confirmed) ) {
        const auto answer =
            QMessageBox::question(this, text("Подтверждение сохранения", "Confirm save"),
                                  (choosePath ? text("Перезаписать файл?\n", "Overwrite file?\n")
                                              : text("Сохранить изменения в файл?\n", "Save changes to file?\n")) +
                                      path,
                                  QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
        if( answer != QMessageBox::Save ) {
            closing_ = false;
            return;
        }
    }
    checkpointView(view);
    const auto prepared = view->document()->prepareSave(pathBytes(path));
    startJob(
        text("Сохранение", "Saving"),
        [prepared](const Task &task) {
            JobResult result;
            try {
                prepared.write(task);
            } catch( const CommittedSaveError &error ) {
                result.text = QString::fromUtf8(error.what());
            }
            return result;
        },
        [this, view, prepared, after](JobResult result) {
            view->document()->finishSave(prepared);
            view->reload(false);
            statusBar()->showMessage(text("Сохранено", "Saved"), 5000);
            if( !result.text.isEmpty() ) {
                closing_ = false;
                QMessageBox::warning(this, "myhexeditor", result.text);
            } else if( after ) {
                after();
            }
        });
}

void MainWindow::checkpointView(HexView *view)
{
    const auto tags = view->document()->sessionPath() + "/annotations.tags";
    if( view->annotationsDirty() ) {
        exportTags(tags, view->document()->path(), view->annotations);
    } else if( ::unlink(tags.c_str()) != 0 && errno != ENOENT ) {
        throw Error(systemError("remove stale annotation checkpoint", tags));
    }
    view->document()->checkpoint(view->annotationsDirty());
}

void MainWindow::deleteTab(HexView *view)
{
    if( resultView_ == view ) {
        resultView_ = nullptr;
        resultModel_->replace({});
    }
    const int index = tabs_->indexOf(view);
    if( index >= 0 ) {
        tabs_->removeTab(index);
        delete view;
    }
    if( !tabs_->count() && !closing_ ) {
        addDocument(std::make_shared<Document>());
    }
}

bool MainWindow::closeTab(int index)
{
    if( busy_ || index < 0 || index >= tabs_->count() ) {
        return false;
    }
    auto *view = static_cast<HexView *>(tabs_->widget(index));
    if( view->annotationsDirty() ) {
        tabs_->setCurrentWidget(view);
        const auto answer = QMessageBox::question(
            this, "myhexeditor", text("Сохранить разметку в TAG-файл?", "Save annotations to a TAG file?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if( (answer != QMessageBox::Save && answer != QMessageBox::Discard) ||
            (answer == QMessageBox::Save && !exportAnnotations()) ) {
            closing_ = false;
            return false;
        }
    }
    if( view->document()->dirty() ) {
        tabs_->setCurrentWidget(view);
        const auto answer =
            QMessageBox::question(this, "myhexeditor",
                                  text("Сохранить изменения перед закрытием?\n", "Save changes before closing?\n") +
                                      QString::fromStdString(view->document()->path()),
                                  QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if( answer != QMessageBox::Save && answer != QMessageBox::Discard ) {
            closing_ = false;
            return false;
        }
        if( answer == QMessageBox::Save ) {
            saveView(
                view, view->readOnly(),
                [this, view] {
                    deleteTab(view);
                    if( closing_ ) {
                        close();
                    }
                },
                true);
            return false;
        }
    }
    deleteTab(view);
    return true;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if( busy_ ) {
        cancelled_.store(true);
        event->ignore();
        return;
    }
    closing_ = true;
    try {
        while( tabs_->count() ) {
            if( !closeTab(0) ) {
                event->ignore();
                return;
            }
        }
        QSettings settings;
        settings.setValue("geometry", saveGeometry());
        settings.setValue("layout", saveState(LayoutVersion));
        event->accept();
    } catch( const std::exception &error ) {
        closing_ = false;
        event->ignore();
        QMessageBox::critical(this, "myhexeditor", QString::fromUtf8(error.what()));
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if( !busy_ && event->mimeData()->hasUrls() ) {
        event->acceptProposedAction();
    }
}
void MainWindow::dropEvent(QDropEvent *event)
{
    if( !busy_ ) {
        for( const auto &url : event->mimeData()->urls() ) {
            if( url.isLocalFile() ) {
                safe([&] { openPath(url.toLocalFile()); });
            }
        }
        event->acceptProposedAction();
    }
}

void MainWindow::copy(bool cut, bool formatted)
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    const auto selected = view->selection();
    if( !selected.second ) {
        return;
    }
    if( cut && view->readOnly() ) {
        throw Error("Document is read-only");
    }
    const auto source = view->snapshot();
    std::vector<Piece> ranges;
    Offset skip = selected.first, remaining = selected.second;
    for( auto piece : source.pieces() ) {
        if( skip >= piece.length ) {
            skip -= piece.length;
            continue;
        }
        piece.offset += skip;
        piece.length = std::min(piece.length - skip, remaining);
        ranges.push_back(piece);
        remaining -= piece.length;
        skip = 0;
        if( !remaining ) {
            break;
        }
    }
    clipboard_ = Snapshot::fromPieces(ranges);
    clipboardOwner_ = view->document();
    if( selected.second <= 1024 * 1024 ) {
        auto *mime = new QMimeData;
        const auto bytes = source.read(selected.first, static_cast<std::size_t>(selected.second));
        mime->setData("application/x-myhexeditor-bytes",
                      QByteArray(reinterpret_cast<const char *>(bytes.data()), static_cast<int>(bytes.size())));
        mime->setText(QString::fromStdString(
            formatted ? dump(source, selected.first, static_cast<std::size_t>(selected.second)) : hex(bytes, true)));
        QApplication::clipboard()->setMimeData(mime);
    } else {
        QApplication::clipboard()->clear();
        statusBar()->showMessage(text("Диапазон помещён во внутренний буфер; экспорт доступен через меню Файл",
                                      "Range copied to internal clipboard; File menu can export it"),
                                 7000);
    }
    if( cut ) {
        view->edit(selected.first, selected.second, {});
    }
}

void MainWindow::paste()
{
    auto *view = currentView();
    if( !view || view->readOnly() ) {
        return;
    }
    const auto selected = view->selection();
    const auto *mime = QApplication::clipboard()->mimeData();
    if( mime && mime->hasFormat("application/x-myhexeditor-bytes") ) {
        const auto data = mime->data("application/x-myhexeditor-bytes");
        view->edit(selected.first,
                   selected.second ? selected.second
                                   : (view->insertMode() ? 0
                                                         : std::min<Offset>(static_cast<Offset>(data.size()),
                                                                            view->snapshot().size() - selected.first)),
                   Bytes(data.begin(), data.end()));
    } else if( mime && mime->hasText() ) {
        const auto value = mime->text();
        Bytes data;
        if( view->textMode() ) {
            data = view->encodeText(value);
        } else {
            data = parseHex(value.toStdString());
        }
        view->edit(selected.first,
                   selected.second ? selected.second
                                   : (view->insertMode() ? 0
                                                         : std::min<Offset>(static_cast<Offset>(data.size()),
                                                                            view->snapshot().size() - selected.first)),
                   data);
    } else if( clipboard_.size() ) {
        const auto removed =
            selected.second
                ? selected.second
                : (view->insertMode() ? 0 : std::min(clipboard_.size(), view->snapshot().size() - selected.first));
        const auto document = view->document();
        const auto source = clipboard_;
        startJob(
            text("Вставка", "Paste"),
            [document, source](const Task &task) {
                JobResult result;
                result.snapshot = document->stageSnapshot(source, task);
                return result;
            },
            [view, selected, removed](JobResult result) {
                const auto length = result.snapshot.size();
                view->snapshotEdit(selected.first, removed, result.snapshot);
                view->setCursor(selected.first + length);
            });
    }
}

void MainWindow::selectRange()
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    bool accepted = false;
    const auto start =
        QInputDialog::getText(this, text("Выделение", "Selection"), text("Начальный адрес", "Start offset"),
                              QLineEdit::Normal, offsetText(view->cursor()), &accepted);
    if( !accepted ) {
        return;
    }
    const auto length =
        QInputDialog::getText(this, text("Выделение", "Selection"), text("Длина в байтах", "Length in bytes"),
                              QLineEdit::Normal, "1", &accepted);
    if( accepted ) {
        view->select(parseOffset(start.toStdString()), parseOffset(length.toStdString()));
    }
}

std::pair<Offset, Offset> MainWindow::selectedOrAll(HexView *view) const
{
    const auto selected = view->selection();
    return selected.second ? selected : std::make_pair(Offset(0), view->snapshot().size());
}

void MainWindow::fill()
{
    auto *view = currentView();
    if( !view || view->readOnly() ) {
        return;
    }
    const auto selected = view->selection();
    if( !selected.second ) {
        throw Error("Select a byte range first");
    }
    bool accepted = false;
    const auto pattern =
        QInputDialog::getText(this, text("Заполнение", "Fill"), text("Повторяемый шаблон HEX", "Repeating HEX pattern"),
                              QLineEdit::Normal, "00", &accepted);
    if( accepted ) {
        view->patternEdit(selected.first, selected.second, selected.second, parseHex(pattern.toStdString()));
    }
}

void MainWindow::insertBytes()
{
    auto *view = currentView();
    if( !view || view->readOnly() ) {
        return;
    }
    bool accepted = false;
    const auto count = QInputDialog::getText(this, text("Вставка", "Insert"),
                                             text("Количество нулевых байтов", "Number of zero bytes"),
                                             QLineEdit::Normal, "1", &accepted);
    if( accepted ) {
        view->patternEdit(view->cursor(), 0, parseOffset(count.toStdString()), {0});
    }
}

void MainWindow::exportSelection()
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    const auto selected = selectedOrAll(view);
    const auto path = QFileDialog::getSaveFileName(this, text("Экспорт диапазона", "Export range"));
    if( path.isEmpty() ) {
        return;
    }
    checkOutputPath(path);
    const auto state = view->snapshot();
    // Экспорт в исходник разрушил бы действительность снимков; такой путь отклоняется до запуска задачи.
    struct stat target
    {
    };
    if( ::stat(pathBytes(path).c_str(), &target) == 0 ) {
        for( const auto &piece : state.pieces() ) {
            auto source = std::dynamic_pointer_cast<FileSource>(piece.source);
            if( source && source->stamp().st_dev == target.st_dev && source->stamp().st_ino == target.st_ino ) {
                throw Error("Export destination is a document source; use Save");
            }
        }
    }
    startJob(
        text("Экспорт", "Export"),
        [state, path, selected](const Task &task) {
            atomicExport(state, pathBytes(path), selected.first, selected.second, task);
            return JobResult{};
        },
        [this](JobResult) { statusBar()->showMessage(text("Экспорт завершён", "Export complete"), 5000); });
}

void MainWindow::showResults(HexView *view, std::vector<Result> rows)
{
    resultView_ = view;
    resultRevision_ = view->revision();
    resultModel_->replace(std::move(rows));
    results_->parentWidget()->show();
    statusBar()->showMessage(text("Результатов: ", "Results: ") + QString::number(resultModel_->rows.size()) +
                                 text(" (лимит 100000)", " (limit 100000)"),
                             10000);
}

void MainWindow::runSearch(bool all, bool backward)
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    Search search;
    if( searchType_->currentIndex() == 0 ) {
        search = parseSearchHex(pattern_->text().toStdString());
    } else {
        const auto bytes = pattern_->text().toUtf8();
        search.bytes.assign(bytes.begin(), bytes.end());
    }
    search.caseInsensitive = ignoreCase_->isChecked();
    if( search.bytes.empty() ) {
        throw Error("Search pattern is empty");
    }
    const auto state = view->snapshot();
    const auto selected = view->selection();
    const auto cursor = selected.second ? selected.first : view->cursor();
    const auto start = selected.second && cursor < state.size() ? cursor + 1 : cursor;
    startJob(
        text("Поиск", "Search"),
        [state, search, cursor, start, all, backward](const Task &task) {
            JobResult result;
            auto match = [&](Offset offset) {
                result.rows.push_back({offset, search.bytes.size(), {}});
                return all && result.rows.size() < ResultLimit;
            };
            if( all ) {
                myhexeditor::find(state, search, 0, state.size(), match, task);
            } else if( backward ) {
                if( cursor ) {
                    myhexeditor::find(state, search, 0,
                                      std::min(state.size(), checkedAdd(cursor, search.bytes.size() - 1)), match, task,
                                      true);
                }
                if( result.rows.empty() ) {
                    myhexeditor::find(state, search, cursor, state.size() - cursor, match, task, true);
                }
            } else {
                myhexeditor::find(state, search, start, state.size() - start, match, task);
                if( result.rows.empty() && start ) {
                    myhexeditor::find(state, search, 0,
                                      std::min(state.size(), checkedAdd(start, search.bytes.size() - 1)), match, task);
                }
            }
            return result;
        },
        [this, view](JobResult result) {
            if( !result.rows.empty() ) {
                view->select(result.rows[0].offset, result.rows[0].length);
            }
            showResults(view, std::move(result.rows));
        });
}

void MainWindow::replaceAll()
{
    auto *view = currentView();
    if( !view || view->readOnly() ) {
        return;
    }
    if( QMessageBox::question(this, "myhexeditor",
                              text("Заменить все неперекрывающиеся совпадения?",
                                   "Replace all non-overlapping matches?")) != QMessageBox::Yes ) {
        return;
    }
    Search search;
    if( searchType_->currentIndex() == 0 ) {
        search = parseSearchHex(pattern_->text().toStdString());
    } else {
        const auto bytes = pattern_->text().toUtf8();
        search.bytes.assign(bytes.begin(), bytes.end());
    }
    search.caseInsensitive = ignoreCase_->isChecked();
    const auto data = parseHex(replacement_->text().toStdString());
    const auto state = view->snapshot();
    const auto annotations = view->annotations;
    startJob(
        text("Замена", "Replace"),
        [state, search, data, annotations](const Task &task) {
            JobResult result;
            result.annotations = annotations;
            struct Endpoint
            {
                Offset position;
                std::size_t tag;
                bool end;
            };
            std::vector<Endpoint> endpoints;
            for( std::size_t i = 0; i < annotations.size(); ++i ) {
                endpoints.push_back({annotations[i].begin, i, false});
                endpoints.push_back({annotations[i].end, i, true});
            }
            std::sort(endpoints.begin(), endpoints.end(),
                      [](const Endpoint &a, const Endpoint &b) { return a.position < b.position; });
            std::size_t next = 0;
            Offset oldBoundary = 0, newBoundary = 0;
            auto assign = [&](const Endpoint &point, Offset position) {
                auto &tag = result.annotations[point.tag];
                if( point.end ) {
                    tag.end = position;
                } else {
                    tag.begin = position;
                }
            };
            const auto replaced =
                replaceMatches(state, search, data, 0, state.size(), task,
                               [&](Offset oldStart, Offset oldEnd, Offset newStart, Offset newEnd) {
                                   while( next < endpoints.size() && endpoints[next].position <= oldStart ) {
                                       const auto &point = endpoints[next++];
                                       assign(point, newStart - (oldStart - point.position));
                                   }
                                   while( next < endpoints.size() && endpoints[next].position < oldEnd ) {
                                       assign(endpoints[next++], newStart);
                                   }
                                   oldBoundary = oldEnd;
                                   newBoundary = newEnd;
                               });
            while( next < endpoints.size() ) {
                const auto &point = endpoints[next++];
                assign(point, newBoundary + point.position - oldBoundary);
            }
            result.annotations.erase(std::remove_if(result.annotations.begin(), result.annotations.end(),
                                                    [](const Annotation &tag) { return tag.begin >= tag.end; }),
                                     result.annotations.end());
            result.snapshot = replaced.snapshot;
            result.replacements = replaced.count;
            return result;
        },
        [this, view](JobResult result) {
            if( result.replacements ) {
                view->analyzedEdit(result.snapshot, std::move(result.annotations));
            }
            statusBar()->showMessage(text("Замен: ", "Replacements: ") + QString::number(result.replacements), 8000);
        });
}

void MainWindow::compareFiles()
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    const auto path = QFileDialog::getOpenFileName(this, text("Сравнить с файлом", "Compare with file"));
    if( path.isEmpty() ) {
        return;
    }
    const auto state = view->snapshot();
    const auto otherDocument = std::make_shared<Document>(pathBytes(path));
    const auto other = otherDocument->snapshot();
    startJob(
        text("Сравнение", "Comparison"),
        [state, other](const Task &task) {
            JobResult result;
            compare(
                state, other,
                [&](Difference difference) {
                    result.differences.push_back(difference);
                    result.rows.push_back({difference.offset, difference.length, "Difference"});
                    return result.rows.size() < ResultLimit;
                },
                task);
            return result;
        },
        [this, view, path, otherDocument](JobResult result) {
            view->highlights = result.differences;
            view->viewport()->update();
            showResults(view, std::move(result.rows));
            auto *dock = findChild<QDockWidget *>("comparisonDock");
            if( dock->widget() ) {
                delete dock->widget();
            }
            auto *otherView = new HexView(otherDocument, dock);
            otherView->setObjectName("comparisonView");
            otherView->setReadOnly(true);
            otherView->highlights = result.differences;
            otherView->setColumns(8);
            dock->setWidget(otherView);
            dock->setWindowTitle(text("Сравнение: ", "Comparison: ") + QFileInfo(path).fileName());
            connect(view, &HexView::cursorMoved, otherView, [view, otherView] {
                const QSignalBlocker block(otherView);
                otherView->setCursor(view->cursor());
            });
            connect(otherView, &HexView::cursorMoved, view, [view, otherView] {
                const QSignalBlocker block(view);
                view->setCursor(otherView->cursor());
            });
            connect(view, &HexView::viewScrolled, otherView, [otherView](qulonglong offset) {
                const QSignalBlocker block(otherView);
                otherView->scrollToOffset(offset);
            });
            connect(otherView, &HexView::viewScrolled, view, [view](qulonglong offset) {
                const QSignalBlocker block(view);
                view->scrollToOffset(offset);
            });
            dock->show();
        });
}

void MainWindow::calculateChecksum()
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    bool accepted = false;
    const auto algorithm =
        QInputDialog::getItem(this, text("Контрольная сумма", "Checksum"), text("Алгоритм", "Algorithm"),
                              {"sha256", "sha512", "sha384", "sha224", "sha1", "md5", "crc32"}, 0, false, &accepted);
    if( !accepted ) {
        return;
    }
    const auto state = view->snapshot();
    const auto selected = selectedOrAll(view);
    startJob(
        algorithm,
        [state, selected, algorithm](const Task &task) {
            JobResult result;
            result.text =
                QString::fromStdString(checksum(state, algorithm.toStdString(), selected.first, selected.second, task));
            return result;
        },
        [this, algorithm](JobResult result) {
            auto *dialog = new QDialog(this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle(algorithm);
            auto *layout = new QVBoxLayout(dialog);
            auto *value = new QLineEdit(result.text, dialog);
            value->setReadOnly(true);
            layout->addWidget(value);
            dialog->resize(650, 100);
            dialog->show();
        });
}

void MainWindow::addAnnotation()
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    auto selected = view->selection();
    if( !selected.second ) {
        if( view->cursor() == view->snapshot().size() ) {
            return;
        }
        selected = {view->cursor(), 1};
    }
    bool accepted = false;
    const auto name = QInputDialog::getText(this, text("Закладка", "Annotation"), text("Комментарий", "Comment"),
                                            QLineEdit::Normal, {}, &accepted);
    if( !accepted ) {
        return;
    }
    const auto color = QColorDialog::getColor(QColor("#83cf45"), this);
    if( !color.isValid() ) {
        return;
    }
    view->annotations.push_back(
        {selected.first, selected.first + selected.second, name.toStdString(), color.name().toStdString()});
    view->markAnnotationsModified();
    checkpointTimer_->start();
    std::vector<Result> rows;
    for( const auto &tag : view->annotations ) {
        rows.push_back({tag.begin, tag.end - tag.begin, QString::fromStdString(tag.text)});
    }
    showResults(view, std::move(rows));
    view->viewport()->update();
}

void MainWindow::importAnnotations(bool asTemplate)
{
    auto *view = currentView();
    if( !view ) {
        return;
    }
    const auto path = QFileDialog::getOpenFileName(this, asTemplate ? text("Шаблон", "Template") : "TAG", {},
                                                   "XML TAG (*.tags *.template *.Template *.xml);;All files (*)");
    if( path.isEmpty() ) {
        return;
    }
    auto tags = importTags(pathBytes(path), view->snapshot().size(), asTemplate ? view->cursor() : 0);
    auto combined = view->annotations;
    combined.insert(combined.end(), tags.begin(), tags.end());
    validateAnnotations(combined);
    view->annotations = std::move(combined);
    view->markAnnotationsModified();
    checkpointTimer_->start();
    std::vector<Result> rows;
    for( const auto &tag : view->annotations ) {
        rows.push_back({tag.begin, tag.end - tag.begin, QString::fromStdString(tag.text)});
    }
    showResults(view, std::move(rows));
    view->viewport()->update();
}

bool MainWindow::exportAnnotations()
{
    auto *view = currentView();
    if( !view ) {
        return false;
    }
    const auto suggested =
        view->document()->path().empty() ? QString() : QString::fromStdString(view->document()->path()) + ".tags";
    const auto path = QFileDialog::getSaveFileName(this, text("Экспорт TAG", "Export TAG"), suggested, "TAG (*.tags)");
    if( path.isEmpty() ) {
        return false;
    }
    checkOutputPath(path);
    exportTags(pathBytes(path), view->document()->path(), view->annotations);
    view->markAnnotationsModified(false);
    ::unlink((view->document()->sessionPath() + "/annotations.tags").c_str());
    view->document()->checkpoint();
    return true;
}

void MainWindow::checkOutputPath(const QString &path, HexView *allowed) const
{
    struct stat target
    {
    };
    if( ::stat(pathBytes(path).c_str(), &target) != 0 ) {
        return;
    }
    for( auto *view : findChildren<HexView *>() ) {
        if( view == allowed ) {
            continue;
        }
        struct stat named
        {
        };
        const auto documentPath = view->document()->path();
        if( view->snapshot().references(target.st_dev, target.st_ino) ||
            (!documentPath.empty() && ::stat(documentPath.c_str(), &named) == 0 && named.st_dev == target.st_dev &&
             named.st_ino == target.st_ino) ) {
            throw Error("Destination is open in an editor view; close that document or choose another path");
        }
    }
}

void MainWindow::setBusy(bool value)
{
    busy_ = value;
    progress_->setVisible(value);
    cancel_->setVisible(value);
    tabs_->tabBar()->setEnabled(!value);
    editMode_->setEnabled(!value && currentView());
    insertMode_->setEnabled(!value && currentView());
    for( int i = 0; i < tabs_->count(); ++i ) {
        static_cast<HexView *>(tabs_->widget(i))->setBusy(value);
    }
    refresh();
}

void MainWindow::startJob(const QString &title, std::function<JobResult(const Task &)> work,
                          std::function<void(JobResult)> finish)
{
    if( busy_ ) {
        return;
    }
    cancelled_.store(false);
    done_.store(0);
    total_.store(0);
    finish_ = std::move(finish);
    Task task;
    task.cancel = &cancelled_;
    task.progress = [this](Offset done, Offset total) {
        done_.store(done);
        total_.store(total);
    };
    future_ = std::async(std::launch::async, [work, task] { return work(task); });
    setBusy(true);
    statusBar()->showMessage(title);
    jobTimer_->start();
}

void MainWindow::pollJob()
{
    if( !future_.valid() ) {
        return;
    }
    const auto total = total_.load();
    if( total ) {
        progress_->setRange(0, 1000);
        progress_->setValue(static_cast<int>(static_cast<long double>(done_.load()) * 1000 / total));
    } else {
        progress_->setRange(0, 0);
    }
    if( future_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready ) {
        return;
    }
    jobTimer_->stop();
    setBusy(false);
    auto finish = std::move(finish_);
    safe([&] {
        try {
            auto result = future_.get();
            statusBar()->clearMessage();
            finish(std::move(result));
        } catch( ... ) {
            closing_ = false;
            throw;
        }
    });
    refresh();
}

} // namespace Gui
} // namespace myhexeditor
