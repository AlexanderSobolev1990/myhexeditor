//----------------------------------------------------------------------------------------------------------------------
/// \file data_interpreter.cpp
/// \brief Компактные строки Binary/ASCII/числа, полные значения доступны для копирования

#include "data_interpreter.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHeaderView>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace myhexeditor
{
namespace Gui
{

QString DataInterpreter::text(const char *ru, const char *en) const
{
    return QString::fromUtf8(russian_ ? ru : en);
}

DataInterpreter::DataInterpreter(bool russian, QWidget *parent) : QWidget(parent), russian_(russian)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *options = new QHBoxLayout;
    endian_ = new QComboBox(this);
    endian_->setObjectName("interpreterEndian");
    endian_->addItems({"Little Endian", "Big Endian"});
    endian_->setToolTip(text("Порядок байтов числовых значений", "Byte order for numeric values"));
    unsigned_ = new QCheckBox(text("Без знака", "Unsigned"), this);
    unsigned_->setObjectName("interpreterUnsigned");
    options->addWidget(endian_, 1);
    options->addWidget(unsigned_);
    layout->addLayout(options);
    table_ = new QTableWidget(10, 2, this);
    table_->setObjectName("dataInterpreter");
    table_->setHorizontalHeaderLabels({text("Тип", "Type"), text("Значение", "Value")});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setAlternatingRowColors(true);
    table_->setWordWrap(false);
    table_->verticalHeader()->setMinimumSectionSize(0);
    const QStringList labels = {"Binary",
                                "ASCII",
                                text("8 бит", "8 bit"),
                                text("16 бит", "16 bit"),
                                text("32 бита", "32 bit"),
                                text("64 бита", "64 bit"),
                                "Float (32)",
                                "Double (64)",
                                "UnixTime 32",
                                "UnixTime 64"};
    for( int row = 0; row < labels.size(); ++row ) {
        table_->setItem(row, 0, new QTableWidgetItem(labels[row]));
        auto *value = new QTableWidgetItem;
        value->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        table_->setItem(row, 1, value);
        table_->setRowHeight(row, std::max(table_->fontMetrics().height(), QFontMetrics(value->font()).height()) + 6);
    }
    table_->item(8, 0)->setToolTip(
        text("32-битное число секунд с 1970-01-01 00:00:00 UTC", "32-bit seconds since 1970-01-01 00:00:00 UTC"));
    table_->item(9, 0)->setToolTip(
        text("64-битное число секунд с 1970-01-01 00:00:00 UTC", "64-bit seconds since 1970-01-01 00:00:00 UTC"));
    auto *copy = new QAction(text("Копировать значение", "Copy value"), table_);
    copy->setObjectName("actionCopyInterpretedValue");
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    table_->addAction(copy);
    table_->setContextMenuPolicy(Qt::ActionsContextMenu);
    connect(copy, &QAction::triggered, this, [this] {
        const auto row = table_->currentRow();
        if( row >= 0 && table_->item(row, 1)->data(Qt::UserRole).toBool() ) {
            QApplication::clipboard()->setText(table_->item(row, 1)->text());
        }
    });
    layout->addWidget(table_, 1);
    connect(endian_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { refresh(); });
    connect(unsigned_, &QCheckBox::toggled, this, [this] { refresh(); });
    refresh();
}

void DataInterpreter::setData(const Bytes &bytes)
{
    bytes_.assign(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(8, bytes.size())));
    refresh();
}

void DataInterpreter::setError(const QString &message)
{
    bytes_.clear();
    refresh();
    table_->setToolTip(message);
    for( int row = 0; row < table_->rowCount(); ++row ) {
        table_->item(row, 1)->setToolTip(message);
    }
}

void DataInterpreter::refresh()
{
    table_->setToolTip({});
    const bool positive = unsigned_->isChecked();
    const ValueType types[] = {ValueType::Binary,
                               ValueType::Ascii,
                               positive ? ValueType::UInt8 : ValueType::Int8,
                               positive ? ValueType::UInt16 : ValueType::Int16,
                               positive ? ValueType::UInt32 : ValueType::Int32,
                               positive ? ValueType::UInt64 : ValueType::Int64,
                               ValueType::Float32,
                               ValueType::Float64,
                               positive ? ValueType::UnixTime32Unsigned : ValueType::UnixTime32,
                               positive ? ValueType::UnixTime64Unsigned : ValueType::UnixTime64};
    const std::size_t sizes[] = {1, 1, 1, 2, 4, 8, 4, 8, 4, 8};
    const auto values = interpretValues(bytes_, endian_->currentIndex() == 1);
    for( int row = 0; row < table_->rowCount(); ++row ) {
        auto *item = table_->item(row, 1);
        const auto found = std::find_if(values.begin(), values.end(),
                                        [&](const InterpretedValue &entry) { return entry.type == types[row]; });
        const bool available = found != values.end();
        const bool valid = available && found->valid;
        item->setData(Qt::UserRole, valid);
        item->setText(!available ? QString::fromUtf8("—")
                      : valid    ? QString::fromStdString(found->value)
                                 : text("Вне диапазона", "Out of range"));
        item->setToolTip(!available
                             ? text("Недостаточно байтов: нужно %1, доступно %2", "Not enough bytes: need %1, have %2")
                                   .arg(static_cast<qulonglong>(sizes[row]))
                                   .arg(static_cast<qulonglong>(bytes_.size()))
                         : valid ? item->text()
                                 : text("Допустимы даты от 0001-01-01 до 9999-12-31 UTC",
                                        "Supported dates: 0001-01-01 through 9999-12-31 UTC"));
    }
}

} // namespace Gui
} // namespace myhexeditor
