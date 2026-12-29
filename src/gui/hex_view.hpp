//----------------------------------------------------------------------------------------------------------------------
/// \file hex_view.hpp
/// \brief Виртуальное представление двоичного документа с точными 64-битными адресами

#pragma once

#include "analysis/analysis.hpp"

#include <QAbstractScrollArea>

namespace myhexeditor
{
namespace Gui
{

class HexView final : public QAbstractScrollArea
{
    Q_OBJECT
public:
    explicit HexView(std::shared_ptr<Document> document, QWidget *parent = nullptr);
    std::shared_ptr<Document> document() const;
    Snapshot snapshot() const;
    Offset cursor() const;
    std::pair<Offset, Offset> selection() const;
    std::uint64_t revision() const;
    bool readOnly() const;
    bool insertMode() const;
    bool textMode() const;
    QByteArray encoding() const;
    void setReadOnly(bool value);
    void setBusy(bool value);
    void setInsertMode(bool value);
    void setColumns(int value);
    void setEncoding(const QByteArray &encoding);
    void setDecimalAddresses(bool value);
    void setCursor(Offset offset, bool extend = false);
    void select(Offset offset, Offset length);
    void reload(bool modified = true);
    void edit(Offset offset, Offset removed, const Bytes &bytes);
    void patternEdit(Offset offset, Offset removed, Offset inserted, const Bytes &pattern);
    void snapshotEdit(Offset offset, Offset removed, const Snapshot &inserted);
    void analyzedEdit(const Snapshot &snapshot, std::vector<Annotation> annotations);
    void scrollToOffset(Offset offset);
    bool annotationsDirty() const
    {
        return annotationsModified_;
    }
    void markAnnotationsModified(bool value = true);
    void markAnnotationsRecovered();
    void undo();
    void redo();
    Bytes encodeText(const QString &text) const;
    std::vector<Annotation> annotations;
    std::vector<Difference> highlights;

signals:
    void changed();
    void cursorMoved();
    void readOnlyChanged(bool value);
    void insertModeChanged(bool value);
    void encodingChanged();
    void annotationsChanged();
    void tabRequested(int direction);
    void problem(const QString &message);
    void copyRequested();
    void pasteRequested();
    void viewScrolled(qulonglong offset);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
    void changeEvent(QEvent *) override;
    bool focusNextPrevChild(bool) override
    {
        return false;
    }

private:
    Offset hit(const QPoint &point, bool *text = nullptr) const;
    void selectMouseByte(Offset offset);
    void ensureVisible();
    void syncScroll();
    void typeText(const QString &text);
    void rememberAnnotations();
    void transformAnnotations(Offset offset, Offset removed, Offset inserted);
    int charWidth() const;
    int lineHeight() const;
    int hexX(int column) const;
    int textX() const;
    std::shared_ptr<Document> document_;
    Snapshot snapshot_;
    Offset cursor_ = 0, anchor_ = 0, topRow_ = 0;
    Offset mouseAnchor_ = 0;
    QPoint mousePoint_;
    std::uint64_t revision_ = 0;
    int columns_ = 16, pending_ = -1;
    bool readOnly_ = true, insert_ = false, text_ = false, busy_ = false, decimal_ = false;
    bool mousePressed_ = false, mouseSelecting_ = false;
    QByteArray encoding_ = "ISO-8859-1";
    struct AnnotationState
    {
        Snapshot snapshot;
        std::vector<Annotation> annotations;
        std::size_t bytes;
    };
    std::vector<AnnotationState> annotationStates_;
    std::vector<Annotation> savedAnnotations_;
    std::size_t annotationBytes_ = 0;
    bool annotationsPrepared_ = false, restoreAnnotations_ = false, annotationsModified_ = false;
    bool annotationsBaselineKnown_ = true;
};

} // namespace Gui
} // namespace myhexeditor
