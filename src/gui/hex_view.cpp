//----------------------------------------------------------------------------------------------------------------------
/// \file hex_view.cpp
/// \brief Отрисовка видимых строк и масштабирование полосы прокрутки без потери точности адресов

#include "hex_view.hpp"

#include <QApplication>
#include <QFocusEvent>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextCodec>
#include <QWheelEvent>

#include <algorithm>
#include <limits>

namespace myhexeditor
{
namespace Gui
{
namespace
{
constexpr int ScrollMaximum = 1000000000;
bool sameAnnotations(const std::vector<Annotation> &first, const std::vector<Annotation> &second)
{
    return first.size() == second.size() &&
           std::equal(first.begin(), first.end(), second.begin(), [](const Annotation &a, const Annotation &b) {
               return a.begin == b.begin && a.end == b.end && a.text == b.text && a.color == b.color;
           });
}
} // namespace

HexView::HexView(std::shared_ptr<Document> document, QWidget *parent)
    : QAbstractScrollArea(parent), document_(std::move(document)), snapshot_(document_->snapshot())
{
    setObjectName("hexView");
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(false);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        const Offset visible = static_cast<Offset>(std::max(1, viewport()->height() / lineHeight() - 1));
        const Offset rows = snapshot_.size() / static_cast<Offset>(columns_) + 1;
        const Offset maximum = rows > visible ? rows - visible : 0;
        topRow_ = maximum <= ScrollMaximum
                      ? static_cast<Offset>(value)
                      : static_cast<Offset>(static_cast<long double>(value) * maximum / ScrollMaximum);
        viewport()->update();
        emit viewScrolled(topRow_ * static_cast<Offset>(columns_));
    });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, viewport(), qOverload<>(&QWidget::update));
    syncScroll();
}

std::shared_ptr<Document> HexView::document() const
{
    return document_;
}
Snapshot HexView::snapshot() const
{
    return snapshot_;
}
Offset HexView::cursor() const
{
    return cursor_;
}
std::uint64_t HexView::revision() const
{
    return revision_;
}
bool HexView::readOnly() const
{
    return readOnly_;
}
bool HexView::insertMode() const
{
    return insert_;
}
bool HexView::textMode() const
{
    return text_;
}
QByteArray HexView::encoding() const
{
    return encoding_;
}
int HexView::charWidth() const
{
    return std::max(1, fontMetrics().horizontalAdvance(QLatin1Char('0')));
}
int HexView::lineHeight() const
{
    return fontMetrics().height() + 4;
}
int HexView::hexX(int column) const
{
    return (19 + column * 3 + column / 8) * charWidth();
}
int HexView::textX() const
{
    return hexX(columns_) + charWidth();
}
std::pair<Offset, Offset> HexView::selection() const
{
    return {std::min(anchor_, cursor_), std::max(anchor_, cursor_) - std::min(anchor_, cursor_)};
}

void HexView::setReadOnly(bool value)
{
    if( readOnly_ == value ) {
        return;
    }
    readOnly_ = value;
    pending_ = -1;
    viewport()->update();
    emit cursorMoved();
    emit readOnlyChanged(value);
}
void HexView::setBusy(bool value)
{
    busy_ = value;
    pending_ = -1;
    viewport()->update();
}
void HexView::setInsertMode(bool value)
{
    insert_ = value;
    pending_ = -1;
    emit cursorMoved();
    emit insertModeChanged(value);
}
void HexView::setColumns(int value)
{
    if( value != 8 && value != 16 && value != 32 ) {
        return;
    }
    columns_ = value;
    ensureVisible();
}
void HexView::setEncoding(const QByteArray &encoding)
{
    if( encoding_ != encoding && QTextCodec::codecForName(encoding) ) {
        encoding_ = encoding;
        viewport()->update();
        emit encodingChanged();
    }
}
void HexView::markAnnotationsModified(bool value)
{
    if( !value ) {
        savedAnnotations_ = annotations;
        annotationsBaselineKnown_ = true;
    }
    const bool modified = value && (!annotationsBaselineKnown_ || !sameAnnotations(annotations, savedAnnotations_));
    if( annotationsModified_ != modified ) {
        annotationsModified_ = modified;
        emit annotationsChanged();
    }
}
void HexView::markAnnotationsRecovered()
{
    // У аварийной сессии нет подтверждённой точки последнего экспорта TAG.
    annotationsBaselineKnown_ = false;
    markAnnotationsModified();
}
void HexView::setDecimalAddresses(bool value)
{
    decimal_ = value;
    viewport()->update();
}

void HexView::syncScroll()
{
    const Offset visible = static_cast<Offset>(std::max(1, viewport()->height() / lineHeight() - 1));
    const Offset rows = snapshot_.size() / static_cast<Offset>(columns_) + 1;
    const Offset maximum = rows > visible ? rows - visible : 0;
    topRow_ = std::min(topRow_, maximum);
    const QSignalBlocker blocker(verticalScrollBar());
    verticalScrollBar()->setRange(0, static_cast<int>(std::min<Offset>(maximum, ScrollMaximum)));
    verticalScrollBar()->setPageStep(maximum > ScrollMaximum ? 1 : static_cast<int>(visible));
    verticalScrollBar()->setValue(maximum <= ScrollMaximum
                                      ? static_cast<int>(topRow_)
                                      : static_cast<int>(static_cast<long double>(topRow_) * ScrollMaximum / maximum));
    horizontalScrollBar()->setRange(0, std::max(0, textX() + (columns_ + 2) * charWidth() - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    viewport()->update();
}

void HexView::ensureVisible()
{
    const auto visibleCursor = mousePressed_ && mouseSelecting_ && cursor_ > anchor_ ? cursor_ - 1 : cursor_;
    const auto row = visibleCursor / static_cast<Offset>(columns_);
    const auto visible = static_cast<Offset>(std::max(1, viewport()->height() / lineHeight() - 1));
    if( row < topRow_ ) {
        topRow_ = row;
    }
    if( row >= topRow_ + visible ) {
        topRow_ = row - visible + 1;
    }
    syncScroll();
}

void HexView::setCursor(Offset offset, bool extend)
{
    cursor_ = std::min(offset, snapshot_.size());
    if( !extend ) {
        anchor_ = cursor_;
    }
    pending_ = -1;
    ensureVisible();
    emit cursorMoved();
}

void HexView::select(Offset offset, Offset length)
{
    checkRange(offset, length, snapshot_.size());
    anchor_ = offset;
    cursor_ = offset + length;
    pending_ = -1;
    ensureVisible();
    emit cursorMoved();
}

void HexView::reload(bool modified)
{
    if( !annotationsPrepared_ ) {
        rememberAnnotations();
    }
    annotationsPrepared_ = false;
    snapshot_ = document_->snapshot();
    bool restored = false;
    for( const auto &state : annotationStates_ ) {
        if( state.snapshot.sameIdentity(snapshot_) ) {
            annotations = state.annotations;
            restored = true;
            break;
        }
    }
    if( restoreAnnotations_ && !restored && !annotations.empty() ) {
        annotations.clear();
        emit problem("Annotation history exceeded its 32 MiB limit; export TAG before long editing sessions");
    }
    restoreAnnotations_ = false;
    cursor_ = std::min(cursor_, snapshot_.size());
    anchor_ = std::min(anchor_, snapshot_.size());
    pending_ = -1;
    if( modified ) {
        ++revision_;
        highlights.clear();
    }
    markAnnotationsModified();
    ensureVisible();
    emit changed();
    emit cursorMoved();
}

void HexView::edit(Offset offset, Offset removed, const Bytes &bytes)
{
    if( readOnly_ || busy_ ) {
        throw Error("Document is read-only or busy");
    }
    rememberAnnotations();
    document_->replace(offset, removed, bytes);
    if( snapshot_.sameIdentity(document_->snapshot()) ) {
        setCursor(offset + bytes.size());
        return;
    }
    transformAnnotations(offset, removed, bytes.size());
    annotationsPrepared_ = true;
    cursor_ = offset + bytes.size();
    anchor_ = cursor_;
    reload();
}

void HexView::transformAnnotations(Offset offset, Offset removed, Offset inserted)
{
    auto transform = [&](Offset position) {
        if( position <= offset ) {
            return position;
        }
        if( position < offset + removed ) {
            return offset;
        }
        return position - removed + inserted;
    };
    for( auto &tag : annotations ) {
        tag.begin = transform(tag.begin);
        tag.end = transform(tag.end);
    }
    annotations.erase(std::remove_if(annotations.begin(), annotations.end(),
                                     [](const Annotation &tag) { return tag.begin >= tag.end; }),
                      annotations.end());
}

void HexView::rememberAnnotations()
{
    std::size_t bytes = sizeof(Annotation) * annotations.size();
    for( const auto &tag : annotations ) {
        bytes += tag.text.size() + tag.color.size();
    }
    if( bytes > 8 * 1024 * 1024 ) {
        throw Error("GUI annotations exceed the 8 MiB working limit; export TAG first");
    }
    AnnotationState state{snapshot_, annotations, bytes};
    auto old = std::find_if(annotationStates_.begin(), annotationStates_.end(),
                            [&](const AnnotationState &entry) { return entry.snapshot.sameIdentity(snapshot_); });
    if( old != annotationStates_.end() ) {
        annotationBytes_ -= old->bytes;
        *old = std::move(state);
    } else {
        annotationStates_.push_back(std::move(state));
    }
    annotationBytes_ += bytes;
    while( annotationStates_.size() > 1 && (annotationBytes_ > 32 * 1024 * 1024 || annotationStates_.size() > 4096) ) {
        annotationBytes_ -= annotationStates_.front().bytes;
        annotationStates_.erase(annotationStates_.begin());
    }
}

void HexView::patternEdit(Offset offset, Offset removed, Offset inserted, const Bytes &pattern)
{
    if( readOnly_ || busy_ ) {
        throw Error("Document is read-only or busy");
    }
    rememberAnnotations();
    document_->fill(offset, removed, inserted, pattern);
    if( snapshot_.sameIdentity(document_->snapshot()) ) {
        pending_ = -1;
        viewport()->update();
        return;
    }
    transformAnnotations(offset, removed, inserted);
    annotationsPrepared_ = true;
    reload();
}

void HexView::snapshotEdit(Offset offset, Offset removed, const Snapshot &inserted)
{
    if( readOnly_ || busy_ ) {
        throw Error("Document is read-only or busy");
    }
    rememberAnnotations();
    document_->replaceSnapshot(offset, removed, inserted);
    if( snapshot_.sameIdentity(document_->snapshot()) ) {
        pending_ = -1;
        viewport()->update();
        return;
    }
    transformAnnotations(offset, removed, inserted.size());
    annotationsPrepared_ = true;
    reload();
}

void HexView::analyzedEdit(const Snapshot &snapshot, std::vector<Annotation> tags)
{
    if( readOnly_ || busy_ ) {
        throw Error("Document is read-only or busy");
    }
    rememberAnnotations();
    document_->applySnapshot(snapshot);
    if( snapshot_.sameIdentity(document_->snapshot()) ) {
        return;
    }
    annotations = std::move(tags);
    annotationsPrepared_ = true;
    reload();
}

void HexView::scrollToOffset(Offset offset)
{
    topRow_ = std::min(offset, snapshot_.size()) / static_cast<Offset>(columns_);
    syncScroll();
}

void HexView::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    if( event->type() == QEvent::FontChange ) {
        syncScroll();
    }
}

void HexView::undo()
{
    if( !readOnly_ && !busy_ && document_->canUndo() ) {
        rememberAnnotations();
        restoreAnnotations_ = true;
        document_->undo();
        reload();
    }
}
void HexView::redo()
{
    if( !readOnly_ && !busy_ && document_->canRedo() ) {
        rememberAnnotations();
        restoreAnnotations_ = true;
        document_->redo();
        reload();
    }
}

void HexView::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), palette().base());
    painter.translate(-horizontalScrollBar()->value(), 0);
    const int line = lineHeight(), width = charWidth();
    painter.fillRect(horizontalScrollBar()->value(), 0, viewport()->width(), line, palette().alternateBase());
    painter.setPen(palette().text().color());
    painter.drawText(width, fontMetrics().ascent() + 2, decimal_ ? "Address (DEC)" : "Address (HEX)");
    for( int column = 0; column < columns_; ++column ) {
        painter.drawText(hexX(column), fontMetrics().ascent() + 2,
                         QString::number(column, 16).toUpper().rightJustified(2, '0'));
    }
    painter.drawText(textX(), fontMetrics().ascent() + 2, QString::fromLatin1(encoding_));
    const auto selected = selection();
    const int visible = std::min(10000, std::max(1, viewport()->height() / line));
    try {
        for( int row = 0; row < visible; ++row ) {
            const Offset at = (topRow_ + static_cast<Offset>(row)) * static_cast<Offset>(columns_);
            if( at > snapshot_.size() ) {
                break;
            }
            const auto bytes = snapshot_.read(at, static_cast<std::size_t>(std::min<Offset>(
                                                      static_cast<Offset>(columns_ + 4), snapshot_.size() - at)));
            const int y = (row + 1) * line;
            if( row % 2 ) {
                painter.fillRect(horizontalScrollBar()->value(), y, viewport()->width(), line,
                                 palette().alternateBase());
            }
            painter.setPen(palette().text().color());
            painter.drawText(width, y + fontMetrics().ascent() + 2,
                             QString::number(at, decimal_ ? 10 : 16).toUpper().rightJustified(16, '0'));
            for( int column = 0; column < columns_; ++column ) {
                const Offset pos = at + static_cast<Offset>(column);
                if( pos > snapshot_.size() ) {
                    break;
                }
                const QRect hexRect(hexX(column) - 1, y, width * 2 + 2, line);
                const QRect textRect(textX() + column * width - 1, y, width + 2, line);
                QColor background;
                for( const auto &tag : annotations ) {
                    if( pos >= tag.begin && pos < tag.end ) {
                        background = QColor(QString::fromStdString(tag.color));
                        break;
                    }
                }
                for( const auto &difference : highlights ) {
                    if( pos >= difference.offset && pos - difference.offset < difference.length ) {
                        background = QColor(255, 190, 80, 110);
                        break;
                    }
                }
                const bool chosen = pos >= selected.first && pos - selected.first < selected.second;
                if( chosen ) {
                    background = palette().highlight().color();
                }
                if( background.isValid() ) {
                    painter.fillRect(hexRect, background);
                    painter.fillRect(textRect, background);
                }
                painter.setPen(chosen ? palette().highlightedText().color() : palette().text().color());
                if( static_cast<std::size_t>(column) < bytes.size() ) {
                    const auto byte = bytes[static_cast<std::size_t>(column)];
                    QString value = QString::number(byte, 16).toUpper().rightJustified(2, '0');
                    if( pos == cursor_ && pending_ >= 0 ) {
                        value[0] = QChar("0123456789ABCDEF"[pending_]);
                        value[1] = '_';
                    }
                    painter.drawText(hexRect.adjusted(1, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, value);
                    QString character = ".";
                    auto *codec = QTextCodec::codecForName(encoding_);
                    int count = 1;
                    if( encoding_ == "UTF-8" ) {
                        if( (byte & 0xe0) == 0xc0 ) {
                            count = 2;
                        } else if( (byte & 0xf0) == 0xe0 ) {
                            count = 3;
                        } else if( (byte & 0xf8) == 0xf0 ) {
                            count = 4;
                        }
                    } else if( encoding_.startsWith("UTF-16") ) {
                        count = pos % 2 ? 0 : 2;
                    }
                    if( count && static_cast<std::size_t>(column + count) <= bytes.size() ) {
                        const auto decoded =
                            codec->toUnicode(reinterpret_cast<const char *>(bytes.data() + column), count);
                        if( decoded.size() == 1 && decoded[0].isPrint() && decoded[0] != QChar::ReplacementCharacter ) {
                            character = decoded;
                        }
                    }
                    painter.save();
                    painter.setClipRect(textRect);
                    painter.drawText(textRect.adjusted(1, 0, 0, 0), Qt::AlignVCenter, character);
                    painter.restore();
                }
                if( pos == cursor_ && hasFocus() ) {
                    painter.setPen(readOnly_ ? QColor(Qt::gray) : palette().highlight().color());
                    painter.drawRect((text_ ? textRect : hexRect).adjusted(0, 0, -1, -1));
                }
            }
        }
    } catch( const std::exception &error ) {
        painter.setPen(Qt::red);
        painter.drawText(QRect(horizontalScrollBar()->value() + width, line * 2, viewport()->width() - width * 2,
                               viewport()->height() - line * 2),
                         Qt::TextWordWrap, QString::fromUtf8(error.what()));
    }
}

void HexView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    syncScroll();
}

Offset HexView::hit(const QPoint &point, bool *text) const
{
    const int x = point.x() + horizontalScrollBar()->value();
    const int row = std::max(0, point.y() / lineHeight() - 1);
    int column = 0;
    const bool ascii = x >= textX() - 1;
    if( ascii ) {
        column = std::max(0, (x - textX() + 1) / charWidth());
    } else {
        while( column + 1 < columns_ && x >= hexX(column + 1) - 1 ) {
            ++column;
        }
    }
    column = std::min(column, columns_ - 1);
    if( text ) {
        *text = ascii;
    }
    return std::min(snapshot_.size(),
                    (topRow_ + static_cast<Offset>(row)) * static_cast<Offset>(columns_) + static_cast<Offset>(column));
}

void HexView::mousePressEvent(QMouseEvent *event)
{
    const auto x = event->pos().x() + horizontalScrollBar()->value();
    if( event->button() == Qt::LeftButton && event->pos().y() >= lineHeight() && x >= hexX(0) - 1 &&
        x < textX() + columns_ * charWidth() ) {
        setFocus();
        const auto offset = hit(event->pos(), &text_);
        mousePressed_ = true;
        mouseSelecting_ = event->modifiers().testFlag(Qt::ShiftModifier);
        mousePoint_ = event->pos();
        mouseAnchor_ = mouseSelecting_ ? (anchor_ > cursor_ ? anchor_ - 1 : anchor_) : offset;
        if( mouseSelecting_ ) {
            selectMouseByte(offset);
        } else {
            setCursor(offset);
        }
        event->accept();
    }
}

void HexView::selectMouseByte(Offset offset)
{
    // Мышь указывает на байты; ядро хранит исключённую правую границу диапазона.
    if( offset >= mouseAnchor_ ) {
        anchor_ = mouseAnchor_;
        cursor_ = offset + (offset < snapshot_.size() ? 1 : 0);
    } else {
        anchor_ = mouseAnchor_ + (mouseAnchor_ < snapshot_.size() ? 1 : 0);
        cursor_ = offset;
    }
    pending_ = -1;
    ensureVisible();
    emit cursorMoved();
}

void HexView::mouseMoveEvent(QMouseEvent *event)
{
    if( mousePressed_ && event->buttons().testFlag(Qt::LeftButton) && event->pos() != mousePoint_ ) {
        mouseSelecting_ = true;
        mousePoint_ = event->pos();
        selectMouseByte(hit(event->pos()));
        event->accept();
    }
}

void HexView::mouseReleaseEvent(QMouseEvent *event)
{
    if( mousePressed_ && event->button() == Qt::LeftButton ) {
        if( event->pos() != mousePoint_ ) {
            mouseSelecting_ = true;
            selectMouseByte(hit(event->pos()));
        }
        mousePressed_ = mouseSelecting_ = false;
        event->accept();
    }
}

void HexView::focusOutEvent(QFocusEvent *event)
{
    mousePressed_ = mouseSelecting_ = false;
    pending_ = -1;
    viewport()->update();
    QAbstractScrollArea::focusOutEvent(event);
}

void HexView::wheelEvent(QWheelEvent *event)
{
    const auto delta = event->angleDelta().y();
    const auto steps = static_cast<Offset>(std::max(1, std::abs(delta) / 120) * 3);
    if( delta > 0 ) {
        topRow_ = topRow_ > steps ? topRow_ - steps : 0;
    } else if( delta < 0 ) {
        topRow_ = checkedAdd(topRow_, steps);
    }
    syncScroll();
    emit viewScrolled(topRow_ * static_cast<Offset>(columns_));
    event->accept();
}

Bytes HexView::encodeText(const QString &text) const
{
    QTextCodec::ConverterState state(QTextCodec::IgnoreHeader);
    const auto encoded = QTextCodec::codecForName(encoding_)->fromUnicode(text.constData(), text.size(), &state);
    if( state.invalidChars ) {
        throw Error("Character cannot be represented in the selected encoding");
    }
    return Bytes(encoded.begin(), encoded.end());
}

void HexView::typeText(const QString &text)
{
    const Bytes bytes = encodeText(text);
    const auto selected = selection();
    edit(selected.second ? selected.first : cursor_,
         selected.second ? selected.second : (insert_ ? 0 : std::min<Offset>(bytes.size(), snapshot_.size() - cursor_)),
         bytes);
}

void HexView::keyPressEvent(QKeyEvent *event)
{
    try {
        const bool extend = event->modifiers().testFlag(Qt::ShiftModifier);
        if( event->matches(QKeySequence::Copy) ) {
            emit copyRequested();
            return;
        }
        if( event->matches(QKeySequence::Paste) ) {
            emit pasteRequested();
            return;
        }
        if( event->matches(QKeySequence::SelectAll) ) {
            select(0, snapshot_.size());
            return;
        }
        if( (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab) &&
            !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) ) {
            pending_ = -1;
            emit tabRequested(event->key() == Qt::Key_Backtab || extend ? -1 : 1);
            return;
        }
        if( event->key() == Qt::Key_F6 ) {
            text_ = !text_;
            pending_ = -1;
            emit cursorMoved();
            viewport()->update();
            return;
        }
        if( event->key() == Qt::Key_Escape ) {
            pending_ = -1;
            anchor_ = cursor_;
            viewport()->update();
            return;
        }
        const auto columns = static_cast<Offset>(columns_);
        const auto page = columns * static_cast<Offset>(std::max(1, viewport()->height() / lineHeight() - 2));
        if( event->key() == Qt::Key_Left ) {
            setCursor(cursor_ ? cursor_ - 1 : 0, extend);
            return;
        }
        if( event->key() == Qt::Key_Right ) {
            setCursor(cursor_ + (cursor_ < snapshot_.size() ? 1 : 0), extend);
            return;
        }
        if( event->key() == Qt::Key_Up ) {
            setCursor(cursor_ >= columns ? cursor_ - columns : 0, extend);
            return;
        }
        if( event->key() == Qt::Key_Down ) {
            setCursor(cursor_ + std::min(columns, snapshot_.size() - cursor_), extend);
            return;
        }
        if( event->key() == Qt::Key_PageUp ) {
            setCursor(cursor_ > page ? cursor_ - page : 0, extend);
            return;
        }
        if( event->key() == Qt::Key_PageDown ) {
            setCursor(cursor_ + std::min(page, snapshot_.size() - cursor_), extend);
            return;
        }
        if( event->key() == Qt::Key_Home ) {
            setCursor(event->modifiers().testFlag(Qt::ControlModifier) ? 0 : cursor_ / columns * columns, extend);
            return;
        }
        if( event->key() == Qt::Key_End ) {
            setCursor(event->modifiers().testFlag(Qt::ControlModifier)
                          ? snapshot_.size()
                          : std::min(snapshot_.size(), cursor_ / columns * columns + columns),
                      extend);
            return;
        }
        if( readOnly_ || busy_ ) {
            return;
        }
        if( event->key() == Qt::Key_Insert ) {
            setInsertMode(!insert_);
            return;
        }
        if( event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace ) {
            const auto selected = selection();
            if( selected.second ) {
                edit(selected.first, selected.second, {});
            } else if( event->key() == Qt::Key_Backspace && cursor_ ) {
                edit(cursor_ - 1, 1, {});
            } else if( event->key() == Qt::Key_Delete && cursor_ < snapshot_.size() ) {
                edit(cursor_, 1, {});
            }
            return;
        }
        if( event->modifiers().testFlag(Qt::ControlModifier) || event->modifiers().testFlag(Qt::AltModifier) ||
            event->text().isEmpty() ) {
            QAbstractScrollArea::keyPressEvent(event);
            return;
        }
        if( text_ ) {
            typeText(event->text());
            return;
        }
        bool valid = false;
        const int value = event->text().toInt(&valid, 16);
        if( !valid || event->text().size() != 1 || value < 0 || value > 15 ) {
            return;
        }
        if( pending_ < 0 ) {
            pending_ = value;
            viewport()->update();
        } else {
            const auto byte = static_cast<std::uint8_t>(pending_ * 16 + value);
            const auto selected = selection();
            edit(selected.second ? selected.first : cursor_,
                 selected.second ? selected.second : (!insert_ && cursor_ < snapshot_.size() ? 1 : 0), {byte});
        }
    } catch( const std::exception &error ) {
        pending_ = -1;
        emit problem(QString::fromUtf8(error.what()));
    }
}

} // namespace Gui
} // namespace myhexeditor
