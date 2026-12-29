//----------------------------------------------------------------------------------------------------------------------
/// \file main_window.hpp
/// \brief Главное окно, панели анализа и фоновые операции над неизменяемыми снимками

#pragma once

#include "hex_view.hpp"

#include <QMainWindow>
#include <future>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QTableView;
class QTimer;
class QToolBar;

namespace myhexeditor
{
namespace Gui
{

struct Result
{
    Offset offset = 0, length = 0;
    QString text;
};
class ResultModel;
class DataInterpreter;

class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    void openPath(const QString &path);
    void openRecovered(std::unique_ptr<Document> document);
    HexView *currentView() const;
    bool busy() const;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct JobResult
    {
        QString text;
        std::vector<Result> rows;
        std::vector<Difference> differences;
        std::vector<Annotation> annotations;
        Snapshot snapshot;
        Offset replacements = 0;
    };
    QString text(const char *ru, const char *en) const;
    QAction *action(const QString &caption, const QString &name, const QKeySequence &shortcut,
                    const std::function<void()> &callback);
    void safe(const std::function<void()> &operation);
    void buildMenus();
    void buildPanels();
    void placeAnalysisPanels();
    void addDocument(std::shared_ptr<Document> document);
    void refresh();
    void updateActionState();
    void switchTab(int direction);
    void updateDetails();
    void saveView(HexView *view, bool saveAs, std::function<void()> after = {}, bool confirmed = false);
    void checkpointView(HexView *view);
    bool closeTab(int index);
    void deleteTab(HexView *view);
    void copy(bool cut = false, bool formatted = false);
    void paste();
    void selectRange();
    void fill();
    void insertBytes();
    void exportSelection();
    void runSearch(bool all, bool backward = false);
    void replaceAll();
    void compareFiles();
    void calculateChecksum();
    void importAnnotations(bool asTemplate);
    bool exportAnnotations();
    void checkOutputPath(const QString &path, HexView *allowed = nullptr) const;
    void addAnnotation();
    void startJob(const QString &title, std::function<JobResult(const Task &)> work,
                  std::function<void(JobResult)> finish);
    void pollJob();
    void setBusy(bool value);
    std::pair<Offset, Offset> selectedOrAll(HexView *view) const;
    void showResults(HexView *view, std::vector<Result> rows);
    QTabWidget *tabs_ = nullptr;
    DataInterpreter *interpreter_ = nullptr;
    QPlainTextEdit *disassembly_ = nullptr;
    QTableView *results_ = nullptr;
    ResultModel *resultModel_ = nullptr;
    QLineEdit *pattern_ = nullptr, *replacement_ = nullptr;
    QComboBox *searchType_ = nullptr, *encoding_ = nullptr;
    QCheckBox *ignoreCase_ = nullptr, *editMode_ = nullptr, *insertMode_ = nullptr;
    QLabel *status_ = nullptr, *modificationStatus_ = nullptr, *annotationStatus_ = nullptr;
    QToolBar *toolbar_ = nullptr;
    QAction *saveAction_ = nullptr, *saveAsAction_ = nullptr, *undoAction_ = nullptr, *redoAction_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *cancel_ = nullptr;
    QTimer *jobTimer_ = nullptr, *checkpointTimer_ = nullptr;
    std::vector<QAction *> actions_;
    std::future<JobResult> future_;
    std::function<void(JobResult)> finish_;
    std::atomic<bool> cancelled_{false};
    std::atomic<Offset> done_{0}, total_{0};
    bool busy_ = false, closing_ = false, russian_ = true;
    Snapshot clipboard_;
    std::shared_ptr<Document> clipboardOwner_;
    HexView *resultView_ = nullptr;
    std::uint64_t resultRevision_ = 0;
};

} // namespace Gui
} // namespace myhexeditor
